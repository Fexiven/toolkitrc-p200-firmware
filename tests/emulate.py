#!/usr/bin/env python3
"""Run the real firmware binary in Unicorn against a small model of the STM32F103.

Checks enumeration, commands, the flash dump, and that no forbidden register is
written. It does not model analog behaviour, USB timing or the real bootloader.
"""
import cmath
import pathlib
import re
import struct
import sys
import wave
import zlib

import unicorn as uc
from unicorn import arm_const as arm

EPR, PMA = 0x40005C00, 0x40006000
CAL = (13934, 14006, 16744, 16328, 8407, 8359)  # I_in, I_out at 5 A; V_in, V_out; zero of I_in, I_out


def need(ok, what):
    if not ok:
        sys.exit(f"FAIL: {what}")


class ChargingChip:
    """I2C device at 0x3C with byte registers."""
    def __init__(self):
        self.regs = dict.fromkeys(range(256), 0)
        self.present = True
        self.scl = self.sda = self.pull = 1  # pull: level the chip puts on SDA
        self.state, self.bits, self.reg, self.log = None, [], 0, []

    def lines(self, scl, sda):
        if self.scl and scl and sda != self.sda:
            self.state, self.bits, self.pull = (None if sda else "address"), [], 1
        elif scl and not self.scl and self.state:
            self.bits.append(sda & self.pull)
        elif self.scl and not scl and self.state:
            self.falling()
        self.scl, self.sda = scl, sda

    def falling(self):
        n = len(self.bits)
        if n == 8 and self.state != "read":
            value = int("".join(map(str, self.bits)), 2)
            if self.state == "address":
                if value >> 1 != 0x3C or not self.present:
                    self.state = None
                    return
                self.next = "read" if value & 1 else "register"
            elif self.state == "register":
                self.reg, self.next = value, "write"
            else:
                self.regs[self.reg] = value
                self.log.append((self.reg, value))
            self.pull = 0
        elif n == 9:
            self.pull, self.bits = 1, []
            self.state = None if self.state == "read" else self.next
        if self.state == "read" and len(self.bits) < 8:
            self.pull = self.regs[self.reg] >> (7 - len(self.bits)) & 1
        elif self.state == "read":
            self.pull = 1


class Chip:
    def __init__(self, image, hse=True):
        self.usbc = ChargingChip()
        self.regs = {0x40010804: 0x44444444, 0x40010C04: 0x44444444}
        self.hse = hse
        self.pc15 = 0
        self.ac_module = True
        self.plugged = True  # USB cable to a PC
        self.frame = 0
        self.dma_runs = True
        self.beeper = []  # samples played, timer counts
        self.ratio = 0  # mean output/input ratio of the switch pattern
        self.feeds = 0
        self.tick = 0
        self.tick_every = 3  # SysTick reads per simulated millisecond
        self.frozen = False  # simulated time does not follow instruction count; tests can stop it
        self.epr = [0] * 8
        self.istr = 0
        self.resets = 0
        self.writes = set()
        self.pb = 0xF0
        self.pc_in = 0x6000
        self.pa_out = self.pb_out = 0
        self.adc = None
        self.stage_log, self.duties, self.pwm_update = [], [], False
        self.stage_ok = False  # tests must allow switching
        self.lcd_op, self.lcd_args = 0, bytearray()
        self.win = [0, 239, 0, 239]
        self.pos = 0
        self.fb = bytearray(240 * 240 * 2)
        flash = bytearray(i * 7 & 0xFF for i in range(0x20000))
        flash[0x9000:0x9000 + len(image)] = image
        flash[0x8800:0x8810] = struct.pack("<8H", *CAL, 0x5AC5, 0)
        flash[0x8600:0x863C] = bytes(60)
        struct.pack_into("<H", flash, 0x8610, 0x5AC3)
        struct.pack_into("<h", flash, 0x8630, -100)
        self.flash = bytes(flash)
        mu = self.mu = uc.Uc(uc.UC_ARCH_ARM, uc.UC_MODE_THUMB | uc.UC_MODE_MCLASS)
        mu.mem_map(0x08000000, 0x20000, uc.UC_PROT_ALL)
        mu.mem_write(0x08000000, self.flash)
        mu.hook_add(uc.UC_HOOK_MEM_WRITE, self.flash_write, begin=0x08000000, end=0x0801FFFF)
        self.regs[0x40022010] = 0x80
        self.keys = []
        self.erased = []
        mu.mem_map(0x20000000, 0x2000)
        mu.mem_write(0x20000000, b"\xa5" * 0x2000)
        mu.mem_map(0x1FFFF000, 0x1000, uc.UC_PROT_READ)
        mu.mem_write(0x1FFFF7E0, struct.pack("<H", 128))
        mu.mmio_map(0x40000000, 0x24000, self.read, None, self.write, None)
        mu.mmio_map(0xE000E000, 0x1000, self.sread, None, self.swrite, None)
        sp, pc = struct.unpack_from("<II", image)
        mu.reg_write(arm.UC_ARM_REG_SP, sp)
        self.pc = pc

    def read(self, mu, off, size, _):
        a = 0x40000000 + off
        v = self.regs.get(a, 0)
        if a == 0x40021000:
            return v | (v & 1) << 1 | ((v >> 16) & self.hse) << 17 | ((v >> 24) & 1) << 25
        if a == 0x40021004:
            return v & ~0xC | (v & 3) << 2
        if a == 0x40020000:
            return 2 if self.dma_runs else 0
        if a == 0x40020084:
            return self.beeper_dma()
        if a == 0x40010808:
            return (not self.ac_module) << 14
        if a == 0x40011008:
            return self.pc15 << 15 | self.pc_in
        if a == 0x40010C08:
            return self.pb | (self.usbc.sda & self.usbc.pull) << 11
        if a == 0x40013008:
            return 2
        if a == 0x40012408:
            return v & ~0xC
        if a == 0x40012400:
            return 2
        if EPR <= a < EPR + 32:
            return self.epr[(a - EPR) // 4]
        if a == EPR + 0x44:
            return self.istr
        if a == EPR + 0x48:
            self.frame += self.plugged
            return self.frame & 0x7FF
        return v

    def write(self, mu, off, size, v, _):
        a = 0x40000000 + off
        self.writes.add(a)
        if a == 0x40003000 and v == 0xAAAA:
            self.feeds += 1
        if a in (0x40010C10, 0x40010C14):
            need(v & 0xFFFF in (4, 8, 0xF0, 1 << 10, 1 << 11, 3 << 10, 1 << 12, 1 << 15), f"GPIOB write touches another pin: {v:#x}")
        if a in (0x40010810, 0x40010814):
            need(v & 0xFFFF in (1 << 4, 1 << 6, 1 << 10, 1 << 14, 1 << 15), f"GPIOA write touches another pin: {v:#x}")
        if a == 0x40020080 and v & 1:
            need(v == 0x5B1 and self.regs[a + 8] == 0x4000083C and self.regs[0x4000080C] == 0x100, "beeper DMA")
            self.beeper_from, self.beeper_done = self.tick, 0
        if a == 0x40021000:
            v &= ~0x02020002  # ready flags are read-only
        if a == 0x40022004:
            self.keys = (self.keys + [v])[-2:]
            if self.keys == [0x45670123, 0xCDEF89AB]:
                self.regs[0x40022010] = 0
            return
        if a == 0x40022010:
            old = self.regs[a]
            need(not old & 0x80 or v == 0x80, "flash used while locked")
            if v & 0x40:
                page = self.regs[0x40022014]
                need(v == 0x42 and page % 0x400 == 0 and 0x08009000 <= page < 0x08020000, f"bad erase {page:#x}")
                self.erased.append(page)
                mu.mem_write(page, b"\xff" * 0x400)
                mu.ctl_remove_cache(page, page + 0x400)
        if a == 0x40010810:
            self.pa_out |= v & 0xFFFF
        if a == 0x40010814:
            self.pa_out &= ~v
        if 0x40012C00 <= a < 0x40013000:
            need(self.stage_ok or not v or a not in (0x40012C34, 0x40012C38), "switching outside a test")
            self.regs[a] = v
            if a == 0x40012C34:
                self.duties.append(v)
            # the two channels are written one after the other; both off or both on in the end
            self.pwm_update = a in (0x40012C34, 0x40012C38)
            self.stage_check()
            self.pwm_update = False
        if a == 0x40010C10:
            self.pb_out |= v & 0xFFFF
        if a == 0x40010C14:
            self.pb_out &= ~v
        if a in (0x40010C10, 0x40010C14):
            self.usbc.lines(self.pb_out >> 10 & 1, self.pb_out >> 11 & 1)
        if a in (0x40010804, 0x40010C04):
            self.regs[a] = v
        if a in (0x40010804, 0x40010C04, 0x40010810, 0x40010814, 0x40010C10, 0x40010C14):
            self.stage_check()
        if a == 0x4001300C:
            self.lcd(v & 0xFF)
        if EPR <= a < EPR + 32:
            i = (a - EPR) // 4
            old = self.epr[i]
            self.epr[i] = (old & v & 0x8080) | ((old ^ v) & 0x7070) | (v & 0x070F) | (old & 0x0800)
        elif a == EPR + 0x44:
            self.istr &= v
        else:
            self.regs[a] = v

    def stage(self):
        """Driven level of each power stage pin, None if floating."""
        ca, cb = self.regs.get(0x40010804, 0x44444444), self.regs.get(0x40010C04, 0x44444444)

        tim = {r: self.regs.get(0x40012C00 + r, 0) for r in (0x18, 0x20, 0x2C, 0x34, 0x38, 0x44)}

        def pin(cr, odr, n):
            mode = cr >> 4 * (n - 8) & 15
            if mode == 0xB:  # driven by TIM1
                need(tim[0x18] == 0x6868 and tim[0x20] == 0x55 and tim[0x44] == 0x8000,
                     f"power pin on an unprepared timer: {tim}")
                if tim[0x34 if n in (8, 13) else 0x38]:
                    return "pwm"
                return 0 if n in (8, 9) else 1
            return odr >> n & 1 if mode & 3 else None
        return (pin(ca, self.pa_out, 8), pin(cb, self.pb_out, 13), pin(ca, self.pa_out, 9),
                pin(cb, self.pb_out, 14), pin(cb, self.pb_out, 12))

    def is_off(self):
        """The firmware has switched off: power stage in the off state and its interrupt masked."""
        return self.stage() == OFF and self.mu.reg_read(arm.UC_ARM_REG_PRIMASK) & 1 == 1

    def stage_check(self):
        s = self.stage()
        need(s[0] != 1 and s[2] != 1, f"an upper switch is driven on: {s}")
        if s[4]:
            need(s in ((0, 1, 0, 1, 1), ("pwm",) * 4 + (1,)) or 0 in s and "pwm" in s and self.pwm_update,
                 f"enabled in a bad state: {s}")
        if not self.stage_log or self.stage_log[-1] != s:
            self.stage_log.append(s)

    def flash_write(self, mu, _access, a, size, _value, _user):
        need(size == 2 and self.regs[0x40022010] == 1, f"stray flash write at {a:#x}")
        need(0x08009000 <= a < 0x08020000, f"flash write outside the app area: {a:#x}")
        need(bytes(mu.mem_read(a, 2)) == b"\xff\xff", f"programming a used cell: {a:#x}")

    def lcd(self, b):
        need(not self.pa_out & 0x10, "SPI data while the LCD is not selected")
        if not self.pa_out & 0x40:
            self.lcd_op, self.lcd_args, self.pos = b, bytearray(), 0
            return
        if self.lcd_op in (0x2A, 0x2B):
            self.lcd_args.append(b)
            if len(self.lcd_args) == 4:
                i = 2 * (self.lcd_op - 0x2A)
                self.win[i:i + 2] = struct.unpack(">HH", self.lcd_args)
                need(self.win[i] <= self.win[i + 1] < 240, f"window off screen: {self.win}")
        elif self.lcd_op == 0x2C:
            x0, x1, y0, y1 = self.win
            w = x1 - x0 + 1
            px, half = divmod(self.pos, 2)
            y = y0 + px // w
            need(y <= y1, "too many pixels for the window")
            self.fb[2 * (y * 240 + x0 + px % w) + half] = b
            self.pos += 1

    def text_at(self, x, y, w, name):
        """Read the text in a label back from the drawn pixels, using the firmware's font.
        A small l looks the same as a capital I and is read as I."""
        src = pathlib.Path(__file__).parent.parent.joinpath("firmware/font.h").read_text()
        height, chars = re.search(rf'struct font {name} = \{{ (\d+), "(.*)", {name}_width', src).groups()
        chars = re.sub(r'\\(\d)""|\\(.)', lambda m: chr(int(m[1])) if m[1] else m[2], chars)
        width, offset, data = ([int(v) for v in re.search(rf"{name}_{part}\[\] = \{{([^}}]*)\}}", src)[1].split(",") if v.strip()]
                               for part in ("width", "offset", "data"))
        rows = [[self.fb[2 * ((y + r) * 240 + c):][:2] for c in range(x, x + w)] for r in range(int(height))]
        back = rows[0][0]

        def ink(col, char_width):
            return [p != back for row in rows for p in row[col:col + char_width]]
        glyphs = [(c, n, [data[o + k // 4] >> 6 - k % 4 * 2 & 3 > 0 for k in range(n * int(height))])
                  for c, n, o in zip(chars, width, offset, strict=True)]

        def decode(col):
            if not any(ink(col, w - col)):
                return ""
            for c, n, pixels in glyphs:
                if n <= w - col and any(pixels) | (c == " ") and ink(col, n) == pixels:
                    rest = decode(col + n)
                    if rest is not None:
                        return c + rest
            return None
        return next((t for t in map(decode, range(w)) if t is not None and not t.startswith(" ")), "?")

    def save_png(self, path):
        rows = b""
        for y in range(240):
            rows += b"\0"
            for x in range(240):
                v = int.from_bytes(self.fb[2 * (y * 240 + x):][:2], "big")
                rows += bytes(((v >> 11) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31))

        def chunk(t, d):
            return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
        with open(path, "wb") as f:
            f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 240, 240, 8, 2, 0, 0, 0))
                    + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))

    def sread(self, mu, off, size, _):
        if off == 0x10:
            self.tick += 1
            return 5 | (self.tick % self.tick_every == 0 and not self.frozen) << 16
        return 0

    def swrite(self, mu, off, size, v, _):
        if off == 0xD0C and v == 0x05FA0004:
            self.resets += 1

    def power_button(self):
        for level in (1, 0):
            self.pc15 = level
            self.run(1500000 if self.tick_every > 3 else 400000)

    def beeper_dma(self):
        """Play the ring of samples at 25 per millisecond. Returns how many are left in this round."""
        if not self.regs.get(0x40020080, 0) & 1:
            return self.regs.get(0x40020084, 0)
        ring = struct.unpack("<256H", self.mu.mem_read(self.regs[0x4002008C], 512))
        now = (self.tick - self.beeper_from) * 25 // self.tick_every
        self.beeper += [ring[i % 256] for i in range(self.beeper_done, now)]
        self.beeper_done = now
        return 256 - now % 256

    def refresh_adc(self):
        """What DMA does in the background: fill the eight rounds the firmware reads."""
        if self.regs.get(0x40020008, 0) & 1:
            need(self.regs[0x4002000C] == 48 and self.regs[0x40012434] == 0 | 1 << 5 | 2 << 10 | 3 << 15 | 8 << 20 | 9 << 25,
                 "ADC sequence")
            sums = [round(8 * (self.adc(self, ch) if self.adc else 1000 + ch * 100)) for ch in (0, 1, 2, 3, 8, 9)]
            rows = [min(4095, max(0, (v + i) // 8)) for i in range(8) for v in sums]
            self.mu.mem_write(self.regs[0x40020014], struct.pack("<48H", *rows))

    def timer_irq(self, times):
        """Deliver TIM1 update interrupts by calling the handler."""
        mu = self.mu
        on = [0, 0, 0]
        handler, = struct.unpack("<I", mu.mem_read(0x08009000 + 4 * 41, 4))
        for _ in range(times):
            if not self.regs.get(0x40012C0C, 0) & 1 or mu.reg_read(arm.UC_ARM_REG_PRIMASK) & 1:
                break
            saved = mu.context_save()
            mu.reg_write(arm.UC_ARM_REG_SP, mu.reg_read(arm.UC_ARM_REG_SP) - 64)
            mu.reg_write(arm.UC_ARM_REG_LR, 0x08000001)
            mu.emu_start(handler, 0x08000000, count=300)
            need(mu.reg_read(arm.UC_ARM_REG_PC) == 0x08000000, "interrupt handler returns")
            mu.context_restore(saved)
            n, c1, c2 = (self.regs[0x40012C00 + r] for r in (0x2C, 0x34, 0x38))
            n += 1
            if c1 or c2:
                need(360 <= n <= 9000 and c1 <= n and c2 <= n, f"pattern {n} {c1} {c2}")
                need(all(c == n or c <= n - 24 for c in (c1, c2)), f"off-time too short: {n} {c1} {c2}")
                need(max(c1, c2) >= n - 25, f"both sides are modulated: {n} {c1} {c2}")
            if c1 < 18:  # the drivers swallow very short pulses
                c1 = 0
            if c1 == n or c2 == n:  # leave out the refresh periods
                on = [on[0] + c1, on[1] + c2, on[2] + n]
        if on[1]:
            self.ratio = on[0] / on[1]
        elif not self.regs.get(0x40012C38):
            self.ratio = 0

    def run(self, n=20000):
        while n > 0:
            self.refresh_adc()
            self.timer_irq(16)
            self.mu.emu_start(self.pc | 1, 0, count=min(n, 3000))
            self.pc = self.mu.reg_read(arm.UC_ARM_REG_PC)
            n -= 3000

    def until(self, cond, what, tries=4000):
        for _ in range(tries):
            if cond():
                return
            self.run(3000)
        sys.exit(f"FAIL: timeout: {what} (pc={self.pc:#x})")

    # USB host side
    def word(self, o):
        return self.regs.get(PMA + 2 * o, 0) & 0xFFFF

    def bus_reset(self):
        self.istr |= 0x400
        self.epr = [0] * 8
        self.until(lambda: self.epr[0] & 0x3000 == 0x3000, "EP0 ready after reset")

    def out(self, ep, data, setup=False):
        # The chip refuses a packet, including SETUP, until the last one was collected.
        self.until(lambda: not self.epr[ep] & 0x8000 and (self.epr[ep] >> 12) & 3 == 3, f"EP{ep} OUT ready")
        base = self.word(8 * ep + 4)
        for i in range(0, len(data), 2):
            self.regs[PMA + 2 * (base + i)] = int.from_bytes(data[i:i + 2], "little")
        self.regs[PMA + 2 * (8 * ep + 6)] = 0x8400 | len(data)
        e = self.epr[ep]
        if setup:
            e = e & ~0x3870 | 0x2820 | 0x0040  # both NAK, next IN is DATA1
        else:
            e = e & ~0x3800 | 0x2000
        self.epr[ep] = e | 0x8000

    def in_(self, ep):
        self.until(lambda: (self.epr[ep] >> 4) & 3 in (1, 3), f"EP{ep} IN")
        if (self.epr[ep] >> 4) & 3 == 1:
            return None
        base, n = self.word(8 * ep), self.word(8 * ep + 2)
        need(n <= 64, "packet too long")
        raw = b"".join(self.word(base + i).to_bytes(2, "little") for i in range(0, n, 2))
        self.epr[ep] = (self.epr[ep] & ~0x30 | 0x20 | 0x80) ^ 0x40
        return raw[:n]

    def control_in(self, setup, limit):
        self.out(0, struct.pack("<BBHHH", *setup, limit), True)
        got = b""
        while len(got) < limit:
            p = self.in_(0)
            if p is None:
                return None
            got += p
            if len(p) < 64:
                break
        self.out(0, b"")
        return got

    def control_out(self, setup, data=b""):
        self.out(0, struct.pack("<BBHHH", *setup, len(data)), True)
        if data:
            self.until(lambda: not self.epr[0] & 0x8000, "setup handled")
            self.out(0, data)
        need(self.in_(0) == b"", f"status stage of {setup}")
        self.run(5000)

    def text(self, end):
        got = b""
        while not re.search(end, got[-400:]):
            p = self.in_(1)
            need(p is not None, "bulk IN stalled")
            got += p
        return got.decode()


def configure(c):
    c.until(lambda: c.regs.get(EPR + 0x40) == 0, "USB start")
    c.bus_reset()
    c.control_out((0, 5, 7, 0))
    c.control_out((0, 9, 1, 0))


def ask(c, cmd):
    data = cmd.encode() + b"\n"
    for i in range(0, len(data), 64):
        c.out(1, data[i:i + 64])
    return c.text(rb"\n$").strip()


def turn(c, clicks, knob="V"):
    """Turn a knob; positive clicks go up."""
    shift = 6 if knob == "V" else 4
    for _ in range(abs(clicks)):
        for pins in (1, 0, 2, 3) if clicks > 0 else (2, 0, 1, 3):
            c.pb = 0xF0 & ~(3 << shift) | pins << shift
            c.run(70000)


def press_left(c):
    """Press the left button and return as soon as the firmware has seen it. Simulated time runs
    slowly meanwhile, so this stays a short press; the caller releases the button."""
    c.pc_in, c.tick_every = 0x4000, 40
    for _ in range(200):
        c.run(6000)
        if "btn=1" in ask(c, "read"):
            return
    sys.exit("FAIL: button not seen")


def release(c):
    c.pc_in = 0x6000
    while "btn=0" not in ask(c, "read"):
        c.run(6000)
    c.tick_every = 3


def hold_left(c):
    def clock():
        return int(ask(c, "info").split("up_ms=")[1])
    end = clock() + 800
    c.pc_in = 0x4000
    while clock() < end:
        c.run(30000)
    release(c)


DEFAULTS = (5000, 1000, 1, 25, 25, 100, 10, 5, 3)
RECORD = 2 * (len(DEFAULTS) + 1)


def test_settings_and_fan(image):
    c = Chip(image)
    c.mu.mem_write(0x0801FC00, b"\xff" * 0x400)
    configure(c)

    def record(*v):
        v = (*v, *DEFAULTS[len(v):])
        total = len(v)
        for x in v:
            total = (total * 31 + x) & 0xFFFFFFFF
        return struct.pack(f"<{len(v) + 1}H", *v, (total ^ total >> 16) & 0xFFFF)
    c.tick_every = 1  # saving waits for two seconds
    for n in range(66):  # more than one page of records
        want = record(2000 + n * 10, 100 + n)
        ask(c, f"set {2000 + n * 10} {100 + n}")
        c.until(lambda n=n, want=want: bytes(c.mu.mem_read(0x0801FC00 + n % (0x400 // RECORD) * RECORD, RECORD)) == want, f"record {n} saved")
    need(c.erased == [0x0801FC00], "the page is erased only when it is full")

    def boot(page):
        d = Chip(image)
        d.mu.mem_write(0x0801FC00, page.ljust(0x400, b"\xff"))
        configure(d)
        return d, values(d)
    page = bytes(c.mu.mem_read(0x0801FC00, 0x400))
    _, v = boot(page)
    need((v["set_mv"], v["set_ma"]) == ("2650", "165"), f"settings survive a restart: {v}")
    for bad in (record(40000, 150), record(7000, 150)[:-2], record(7000, 150)[:-1] + b"\0"):
        _, v = boot(record(6000, 150) + bad)
        need(v["set_mv"] == "6000", f"a damaged record is skipped: {v}")
    _, v = boot(b"")
    need(v["set_mv"] == "5000", "defaults on an empty page")

    # menu: hold the left button, knob A selects, knob V changes
    c = Chip(image)
    configure(c)
    c.adc = lambda c, ch: IDLE_ADC[ch]
    c.run(300000)
    hold_left(c)
    turn(c, 3)
    c.run(3000000)
    c.save_png(sys.argv[1].rsplit("/", 1)[0] + "/screen-menu.png")
    lines = [(c.text_at(10, y, 150, "tiny"), c.text_at(160, y, 70, "tiny")) for y in range(31, 132, 20)]
    print(lines)
    need(lines[0] == ("Ramp up", "28 V/s") and lines[2] == ("Minimum input", "10.0 V")
         and lines[4:] == [("Short protection", "0.5 s"), ("Sound", "3")],
         "menu text")
    need(c.text_at(145, 219, 89, "tiny") == "Change \4V\5" and c.text_at(6, 219, 88, "tiny") == "\4A\5 \6Back", "bottom bar")
    config = dict(x.split("=") for x in ask(c, "config").split())
    need(config["ramp_up"] == "28:1:50:0" and config["voltage"] == "5000:100:30000:0", f"config: {config}")
    turn(c, 2, knob="A")
    turn(c, -5)
    need("min_input=95:" in ask(c, "config"), "knob A selects the row")
    turn(c, 9, knob="A")
    turn(c, 9)
    need("sound=5:" in ask(c, "config"), "the last row and the highest value are the end")
    turn(c, -1, knob="A")
    turn(c, 17)
    need("short_off=20:" in ask(c, "config"), "the longest time")
    turn(c, -21)
    c.run(3000000)
    need("short_off=0:" in ask(c, "config") and c.text_at(160, 111, 70, "tiny") == "Off", "zero is off")
    turn(c, -1, knob="A")
    turn(c, -1)
    need("brightness=9:" in ask(c, "config"), "one row up")
    need("set_mv=5000 set_ma=1000" in ask(c, "read"), "the menu leaves voltage and current alone")
    c.save_png(sys.argv[1].rsplit("/", 1)[0] + "/screen-menu.png")
    need(ask(c, "config brightness 3") == "ok", "brightness")
    c.run(3000000)
    need(c.regs[0x40000038] == 300, "brightness reaches the backlight")
    for bad in ("config brightness 11", "config brightness 0", "config nothing 1", "config ramp_up", "config ramp_up 5 5"):
        need(ask(c, bad).startswith("error"), bad)
    c.pc_in = 0x2000
    c.run(1000000)
    c.pc_in = 0x6000
    c.run(1000000)
    need("out=0" in ask(c, "read") and not any(c.duties), "the menu does not let the output be switched on")
    press_left(c)
    release(c)
    c.run(300000)
    need(c.text_at(6, 219, 88, "tiny") == "\4A\5 \6Step", "a short press closes the menu")
    turn(c, 1)
    need("set_mv=5010" in ask(c, "read"), "closing the menu gives the knobs back")

    def fan(raw, chunks):
        """Speeds seen while the temperature reading stays at raw (colder is higher)."""
        c.adc = lambda c, ch: raw if ch == 8 else IDLE_ADC[ch]
        seen = [c.regs[0x40000840]]
        for _ in range(chunks):
            c.run(30000)
            if seen[-1] != c.regs[0x40000840]:
                seen.append(c.regs[0x40000840])
        return seen
    fan(1450, 400)
    need(c.regs[0x40000840] == 0, "off when cool")
    up = fan(500, 12000)     # 57 C
    more = fan(300, 6000)    # 72 C
    down = fan(1250, 40000)  # 33 C
    print("fan up:", up[0], up[1], "...", up[-1], more[-1], "down:", down[-2], down[-1])
    need(up[1] == 480 and 2000 < up[-1] < 2880 and more[-1] == 2880 and down[-1] == 0, "fan range")
    steps = [abs(b - a) for s in (up[1:], more, down[:-1]) for a, b in zip(s, s[1:], strict=False)]
    need(max(steps) <= 14, f"the speed glides: largest step {max(steps)} of 2880")
    print("settings and fan ok")


def test_sounds(image):

    def heard(c, name):
        """Wait for the end of a sound, return the tones (one starts every 80 ms) and save it to listen to."""
        c.until(lambda: c.beeper, f"{name}: the beeper starts")
        c.until(lambda: not c.regs[0x40020080] & 1, f"{name}: the beeper stops", 40000)
        need(c.regs[0x4000083C] == 0, "no current through the silent beeper")
        s, c.beeper = c.beeper, []
        with wave.open(sys.argv[1].rsplit("/", 1)[0] + f"/{name}.wav", "wb") as f:
            f.setparams((1, 2, 25000, 0, "NONE", ""))
            f.writeframes(struct.pack(f"<{len(s)}h", *(v * 11 for v in s)))
        need(max(s) < 2880 and max(s[-250:]) < 60 and max(s[:60]) == 0, f"{name}: fades out")

        def strength(hz, at):
            return abs(sum(v * cmath.exp(-2j * cmath.pi * hz * i / 25000) for i, v in enumerate(s[at:at + 1000]))) / 1000
        tones = [(strength(587, at), strength(880, at)) for at in range(64, len(s) - 1000, 2000)]
        found = "".join("L" if low > high else "H" for low, high in tones if max(low, high) > max(map(max, tones)) / 2)
        need(len(s) < 10000, f"{name} is short")
        print(f"{name}: {len(s) / 25:.0f} ms, peak {max(s)}, {found}")
        return found

    c = Chip(image)
    c.mu.mem_write(0x0801FC00, b"\xff" * 0x400)
    plant = c.adc = Plant()
    c.stage_ok, c.tick_every = True, 16
    configure(c)
    need(heard(c, "power-on") == "LH", "power on")
    plant.vin = 4300
    c.run(1000000)
    need(ask(c, "on") == "INPUT TOO LOW" and heard(c, "refused") == "LL", "refused")
    plant.vin = 23500
    c.run(1000000)
    need(ask(c, "on") == "ok" and heard(c, "start") == "H", "start")
    plant.load = ohms(1)
    need(heard(c, "limit") == "HH", "the current limit")
    c.run(4000000)
    need(not c.beeper, "a limit that stays is heard once")
    plant.load = ohms(0.02)
    need(heard(c, "fault") == "HHH" and values(c)["why"] == "SHORT_CIRCUIT", "a fault")
    plant.load = ohms(1000)
    ask(c, "on")
    heard(c, "start")
    need(ask(c, "off") == "ok" and heard(c, "stop") == "L", "stop")
    need(ask(c, "off") == "ok" and not c.beeper, "nothing to stop")
    c.power_button()
    need(c.pa_out & 1 << 10, "the supply stays on for the sound")
    need(heard(c, "power-off") == "HL", "power off")
    c.until(lambda: not c.pa_out & 1 << 10, "then it goes off")
    c.power_button()
    heard(c, "power-on")
    need(ask(c, "config sound 5") == "ok" and ask(c, "on") == "ok" and heard(c, "loud") == "H", "the loudest")
    need(ask(c, "off") == "ok" and heard(c, "loud-stop") == "L", "the loudest")
    need(ask(c, "config sound 0") == "ok" and ask(c, "on") == "ok", "on without sound")
    c.power_button()
    c.run(300000)
    need(not c.beeper and not c.pa_out & 1 << 10, "sound can be switched off")


def test_update(c, raw):
    raw = raw + b"\xff" * (-len(raw) % 4)
    new = re.sub(rb"p200-open \d\.\d\.\d", b"p200-open 9.9.9", raw)
    need(new != raw, "version string found")
    keep = bytes(c.mu.mem_read(0x08000000, 0x9000))
    for bad in ("ustart b004", "ustart 0", "ustart 101", "w b000 0000", "w 0 000", "w 1 0000", "w fffffffe 0000"):
        need(ask(c, bad).startswith("error"), f"{bad!r} must be refused")
    need(ask(c, f"ustart {len(new):x}") == "ok", "ustart")
    for off in range(0, len(new), 32):
        need(ask(c, f"w {off:x} {new[off:off + 32].hex()}") == "ok", f"write {off:#x}")
    need(ask(c, f"uinstall {len(new):x} 12345678") == "error: crc", "a wrong CRC must be refused")
    need(all(p >= 0x08014000 for p in c.erased), "app untouched before the final check")
    need(ask(c, f"uinstall {len(new):x} {zlib.crc32(new):08x}") == "ok", "uinstall")
    c.regs[EPR + 0x40] = 3
    configure(c)
    need("p200-open 9.9.9" in ask(c, "info"), "the new version runs")
    need(bytes(c.mu.mem_read(0x08009000, len(new))) == new, "app area equals the update")
    need(bytes(c.mu.mem_read(0x08000000, 0x9000)) == keep, "bootloader, settings, calibration unchanged")
    print("self-update ok")


def raw_ma(col, ma):
    return (CAL[4 + col] + ma * (CAL[col] - CAL[4 + col]) / 5000) / 8


def raw_mv(col, mv):
    return mv * (CAL[col] - (100 if col == 2 else 0)) / 16384 / 8  # the test settings trim V_in by -100


OFF = (0, 1, 0, 1, 1)  # power stage: upper switches open, lower switches closed, enabled
IDLE_ADC = {0: raw_ma(0, 0), 1: raw_ma(1, 0), 2: raw_mv(2, 23500), 3: raw_mv(3, 970), 8: 1450, 9: 130}


class Plant:
    """Averaged buck-boost stage with 80 mOhm, a capacitor and a load. Units: mV and mA."""
    def __init__(self, vin=23500):
        self.vin, self.v, self.i = vin, 970.0, 0.0
        self.load = lambda mv: 0
        self.fault = {}
        self.peak_v = self.peak_i = self.low_i = 0

    def __call__(self, c, ch):
        on = c.stage()[4] and c.regs.get(0x40012C38)
        if ch == 0 and on:
            for _ in range(20):
                self.i = self.load(self.v)
                coil = (self.vin * c.ratio * 0.98 - self.v) / 0.08
                self.v = max(0, self.v + max(-3000, min(3000, (coil - self.i) * 0.02)))
            self.peak_v, self.peak_i = max(self.peak_v, self.v), max(self.peak_i, self.i)
            self.low_i = min(self.low_i, self.i)
        elif ch == 0:
            self.i = 0
            self.v += (970 - self.v) * 0.002
        if ch in self.fault and on:
            return self.fault[ch]
        if ch == 0:
            return raw_ma(0, self.i * self.v / self.vin)
        return {1: raw_ma(1, self.i), 2: raw_mv(2, self.vin), 3: raw_mv(3, self.v)}.get(ch, IDLE_ADC[ch])


def ohms(value):
    return lambda mv: mv / value


def values(c):
    return dict(x.split("=") for x in ask(c, "read").split())


def test_output(c):
    c.tick_every = 16  # about one simulated millisecond per plant update
    c.duties.clear()
    plant = c.adc = Plant(4300)
    c.run(100000)
    need(ask(c, "on") == "INPUT TOO LOW" and not c.duties, "refused on USB power")
    plant.vin = 23500
    c.run(100000)
    c.stage_ok = True
    for bad in ("set 30001 100", "set 99 100", "set 2000 10001", "set 2000 9"):
        need(ask(c, bad).startswith("error"), bad)

    def wait(cond, what):
        for _ in range(6000):
            c.run(20000)
            v = values(c)
            need(v["out"] == "1" or not c.is_off(), f"{what}: stopped: {v}")
            if cond(v):
                return v
        sys.exit(f"FAIL: {what}: {v}")

    def settle(mv, what, tolerance=30):
        wait(lambda v: abs(int(v["vout_mv"]) - mv) <= tolerance and v["mode"] == "cv", what)
        c.run(400000)
        v = values(c)
        need(abs(int(v["vout_mv"]) - mv) <= tolerance and v["mode"] == "cv", f"{what} does not stay: {v}")
        return v

    def off():
        ask(c, "off")
        c.until(lambda: c.is_off(), "off", 40000)

    def start(mv=2000, ma=300):
        off()
        plant.load, plant.fault = ohms(1e6), {}
        ask(c, f"set {mv} {ma}")
        need(ask(c, "on") == "ok", "on")
        c.until(lambda: c.stage()[0] == "pwm", "switching starts")
        settle(mv, f"start at {mv}")

    def stopped(why):
        c.until(lambda: c.is_off() and values(c)["out"] == "0", f"{why} stops the output")
        v = values(c)
        need(v["out"] == "0" and v.get("why") == why, f"{why}: {v}")

    # the whole voltage range, from the AC module and from batteries
    for vin, targets in ((23500, (5000, 12000, 20000, 22500, 24500, 30000, 1000, 300, 100)), (10500, (1000, 10000, 12000, 30000)),
                         (29400, (5000, 28000, 30000))):
        plant.vin = vin
        c.run(100000)
        start()
        before = 2000
        for mv in targets:
            ask(c, f"set {mv} 1000")
            plant.load, plant.peak_v = ohms(100), 0
            settle(mv, f"{mv} mV from {vin} mV")
            need(plant.peak_v < max(mv, before) + 350, f"overshoot to {plant.peak_v:.0f} at {mv}")
            before = mv
        off()
        print(f"regulates {min(targets) / 1000:g}-{max(targets) / 1000:g} V from {vin / 1000:g} V")
    plant.vin = 23500
    c.run(300000)
    start()
    settle(2000, "equal voltages next")
    ask(c, "set 23500 1000")
    settle(23500, "output equal to input", 90)

    # ramp down: fast, but slow while the returned energy raises the input voltage
    def drop(rise):
        """Voltage lost in a fixed time while the input rises to 23.5 V + rise."""
        plant.vin = 23500
        c.run(300000)
        start(24000)
        ask(c, "set 5000 300")
        for n in range(1500):
            plant.vin = 23500 + min(rise, n * 10)
            c.run(3000)
        need(not c.is_off(), f"stopped: {values(c)}")
        return 24000 - plant.v
    fast, slow = drop(0), drop(1500)
    print(f"ramp down from 24 V: {fast:.0f} mV, with a rising input {slow:.0f} mV in the same time")
    need(fast > 4000 and slow < fast / 3, "the ramp must slow down when the input voltage rises")
    plant.vin = 23500
    c.run(300000)

    # screen
    start(12000)
    c.run(12000000)
    while not re.fullmatch(r"\d+\.\d\d", big := c.text_at(122, 53, 114, "medium")) or float(big) < 11:  # a digit is being redrawn
        c.run(3000)
    target = c.text_at(168, 101, 68, "small")
    need(c.text_at(145, 219, 89, "tiny") == "Stop\6 \4V\5", "bottom bar")
    need(target == "12.00" and abs(float(big) - 12) < 0.05, f"screen shows {big!r}, target {target!r}")
    need(c.text_at(2, 143, 116, "small") == "0.0 W", "power on the screen")
    column = [int.from_bytes(c.fb[2 * (y * 240 + 191):][:2], "big") for y in range(171, 213)]
    need(0x6D9F in column[:20] and 0x6D9F not in column[20:] and 0xFD2B in column[22:], "voltage above current in the graph")
    scale = float(c.text_at(193, 171, 46, "tiny"))  # the highest value of the last two minutes
    need(scale >= 12 and abs(19 - column.index(0x6D9F) - 12 * 19 / scale) <= 1, f"the graph does not fit its scale of {scale}")

    # current limit with resistors, a battery-like load, a lamp and a short circuit
    def holds(ma, what, mode="cc", tolerance=0.04):
        c.run(30000000)
        seen = [values(c) for _ in range(10)]
        amps = [int(v["iout_ma"]) for v in seen]
        need(all(v["mode"] == mode for v in seen) and ma - 8 - ma * tolerance <= min(amps)
             and max(amps) <= ma + 8 + ma * tolerance, f"{what}: {seen[-1]} {amps}")
        print(f"{what}: {seen[-1]['vout_mv']} mV, {amps[-1]} mA, {mode}")
    for mv, ma, ohm in ((2000, 100, 5), (12000, 1000, 5), (12000, 8000, 1), (5000, 10000, 0.3)):
        start(mv, ma)
        plant.load = ohms(ohm)
        holds(ma, f"limit {ma} mA into {ohm} ohm")
        before = plant.v
        plant.load, plant.peak_v = ohms(1000), 0
        settle(mv, "load removed", 60)
        need(plant.peak_v < max(mv, before) + 1000, f"voltage peak after load removal: {plant.peak_v:.0f}")
    start(16000, 2000)
    plant.load = lambda mv: max(0, (mv - 12000) / 0.05)
    holds(2000, "battery at 12 V", tolerance=0.1)
    start(20000, 100)
    plant.load = lambda mv: max(0, (mv - 16000) / 10)
    holds(100, "LED band")
    need(ask(c, "config short_off 0") == "ok", "short detection off")
    start(5000, 1000)
    plant.load = ohms(0.05)
    holds(1000, "short circuit", tolerance=0.1)
    need(ask(c, "config short_off 1") == "ok", "short detection on")
    for ma, tenths in ((100, 1), (10000, 1), (1000, 5), (10000, 20)):
        plant.load = ohms(1000)
        need(ask(c, f"config short_off {tenths}") == "ok", "short detection time")
        start(5000, ma)
        since = int(ask(c, "info").split("up_ms=")[1])
        plant.load = ohms(0.02)
        c.until(lambda: c.is_off(), f"a short circuit at {ma} mA switches the output off", 40000)
        need(values(c)["why"] == "SHORT_CIRCUIT", f"reason: {values(c)}")
        took = int(ask(c, "info").split("up_ms=")[1]) - since
        print(f"short circuit at {ma} mA: off after {took} ms or less")
        need(tenths * 100 <= took < tenths * 100 + 50, f"short circuit: {took} ms")
    need(ask(c, "config short_off 5") == "ok", "the default time")

    def capacitor(mf, ohm):
        """Empty at first. A starting motor looks like a very large one with a resistor."""
        volts, last, dt = 0, c.tick, 0

        def load(mv):
            nonlocal volts, last, dt
            if c.tick != last:
                last, dt = c.tick, (c.tick - last) / c.tick_every / 20  # the plant asks 20 times per update
            ma = (mv - volts) / ohm
            volts += (mv - volts) * min(1, dt / (ohm * mf))
            return ma
        return load
    for mf, ohm, ma in ((47, 0.03, 300), (220, 0.03, 1000), (90, 0.1, 500), (1000, 0.02, 5000)):
        off()
        ask(c, f"set 5000 {ma}")
        need(ask(c, "on") == "ok", "on")
        c.until(lambda: c.stage()[0] == "pwm", "switching starts")
        plant.v, plant.load = 0, capacitor(mf, ohm)
        c.until(lambda: c.is_off() or plant.v > 700, "0.7 V", 20000)
        need(not c.is_off(), f"{mf} mF at {ma} mA is no short: {values(c)}")
    print("capacitors and motors are no short circuit")
    for mv, ma, ohm in ((5000, 1000, 0.7), (300, 1000, 0.25)):
        plant.load = ohms(1000)
        start(mv, ma)
        plant.load = ohms(ohm)
        holds(ma, f"{ohm} ohm at {mv} mV is no short", tolerance=0.1)

    # power limit
    start(25000, 10000)
    plant.load = ohms(4)
    holds(5000, "100 W on the AC module", "cp")
    c.run(12000000)
    while "?" in (watts := c.text_at(2, 143, 116, "small")):
        c.run(3000)
    need(97 < float(watts.split()[0]) < 103, f"power on the screen: {watts!r}")
    c.save_png(sys.argv[1].rsplit("/", 1)[0] + "/screen-power.png")
    c.usbc.regs.update({0x31: 0xD0, 0x32: 0x05, 0x33: 0x32, 0x35: 0x00})  # 20 V, 2 A
    holds(3873, "100 W shared with 40 W at the USB-C port", "cp")
    need(values(c)["max_w"] in ("59", "60"), "power budget")
    need(c.text_at(94, 219, 51, "tiny") == "\00240W", "charging power on the screen")
    c.usbc.present = False
    holds(5000, "charging chip does not answer", "cp")
    c.usbc.present = True
    c.usbc.regs.update({0x31: 0xFF, 0x32: 0xFF, 0x33: 0xFF, 0x35: 0xFF})
    c.run(12000000)
    need(values(c)["max_w"] == "35", "nonsense from the chip leaves 35 W")
    c.usbc.regs.update({0x31: 0, 0x32: 0, 0x33: 0, 0x35: 0})
    c.ac_module = False
    holds(6250, "the same load on a battery", "cv")
    ask(c, "set 30000 10000")
    plant.load = ohms(3)
    holds(8366, "210 W on a battery", "cp")
    need(c.regs[0x40000840] > 0, "the fan runs at high power")
    c.ac_module = True

    # protections
    for why, ch, raw in (("OVERVOLTAGE", 3, raw_mv(3, 3300)), ("OVERCURRENT", 1, raw_ma(1, 15000)),
                         ("INPUT_TOO_LOW", 2, raw_mv(2, 9000)), ("INPUT_TOO_HIGH", 2, raw_mv(2, 31000)),
                         ("TOO_HOT", 8, 280), ("OUTPUT_TOO_LOW", 3, raw_mv(3, 500)),
                         ("REVERSE_CURRENT", 1, raw_ma(1, -900))):
        start()
        plant.fault, plant.peak_v = {ch: raw}, 0
        stopped(why)
        need(plant.peak_v < 4500, f"{why}: the output ran away to {plant.peak_v:.0f} mV")
        print("stops on", why)
    start()
    c.dma_runs = False
    stopped("NO_MEASUREMENT")
    c.dma_runs = True
    start()
    plant.fault = {3: raw_mv(3, 3300)}
    c.refresh_adc()
    c.timer_irq(8)
    need(c.regs[0x40012C34] == c.regs[0x40012C38] == 0, "the interrupt cuts off within 8 periods")

    # low voltages are steady, also with the smallest limit
    for mv in (100, 300, 500, 1000):
        start(mv, 10)
        plant.load = ohms(1e6)
        low = []
        for _ in range(300):
            c.run(6000)
            low.append(plant.v)
        need(max(low) - min(low) < 25 and values(c)["mode"] == "cv", f"{mv} mV wobbles: {min(low):.0f}-{max(low):.0f}")
    print("steady down to 0.1 V")

    # the sensors are noisy, the display is not
    start(12000)
    plant.load, clean, count = ohms(120), c.adc, [0]

    def noisy(c, ch):
        count[0] += 1
        return clean(c, ch) + (((count[0] * 7919) % 13 - 6) / 8 if ch in (1, 3) else 0)
    c.adc = noisy
    c.run(6000000)
    seen = [values(c) for _ in range(40)]
    for name, spread in (("vout_mv", 5), ("iout_ma", 2)):
        v = [int(x[name]) for x in seen]
        need(max(v) - min(v) <= spread, f"{name} flickers: {min(v)}-{max(v)}")
    c.adc = clean

    # switching off brings the voltage down, but never drains a battery
    start(24000)
    ask(c, "off")
    c.until(lambda: c.is_off(), "off after the ramp", 40000)
    need(plant.v < 700 and "why" not in values(c), f"left on the terminals: {plant.v:.0f} mV")
    start(12600, 2000)
    plant.load = lambda mv: (mv - 12000) / 0.05
    c.run(6000000)
    plant.low_i = 0
    ask(c, "off")
    c.until(lambda: c.is_off(), "off with a battery", 40000)
    v = values(c)
    need(plant.low_i > -1500 and "why" not in v, f"battery current {plant.low_i:.0f} mA, {v}")
    print(f"switch-off with a battery: at most {-plant.low_i:.0f} mA back, for a moment")
    start(24000)
    ask(c, "off")
    c.run(300000)
    need(ask(c, "on") == "ok", "on again during the ramp")
    settle(24000, "back to 24 V")

    # switching on and off
    def press():
        c.pc_in = 0x2000
        c.run(1500000)
        c.pc_in = 0x6000
        c.run(1500000)
    start()
    press()
    c.until(lambda: c.is_off(), "button off", 40000)
    need("why" not in values(c), "no message after a normal switch-off")
    press()
    settle(2000, "button on")
    c.power_button()
    need(c.is_off() and "why" not in values(c), "the power button stops the output, which is no fault")
    c.until(lambda: not c.pa_out & 1 << 10, "the supply goes off after the sound", 40000)
    c.power_button()
    c.run(3000000)
    start()
    c.bus_reset()
    c.until(lambda: c.is_off(), "USB loss stops an output started from the PC")
    configure(c)
    start()
    c.plugged = False
    c.until(lambda: c.is_off(), "pulling the cable stops it too", 40000)
    c.run(3000000)
    need(c.text_at(94, 219, 51, "tiny") == "", "no PC on the screen without the cable")
    c.plugged = True
    c.run(3000000)
    need(values(c)["why"] == "USB_LOST" and c.text_at(94, 219, 51, "tiny") == "\2", "and it works again afterwards")
    start()
    need(ask(c, "ustart 100") == "ok" and c.is_off(), "flash work switches the output off")
    c.adc, c.stage_ok, c.tick_every = None, False, 3
    print("output test ok")


def main():
    with open(sys.argv[2], "rb") as f:
        image = f.read()
    c = Chip(image)
    c.until(lambda: EPR + 0x40 in c.regs and c.regs[EPR + 0x40] == 0, "USB start")
    c.bus_reset()
    dev = c.control_in((0x80, 6, 0x100, 0), 64)
    need(len(dev) == 18 and dev[8:12] == b"\xc0\x16\xdd\x27", "device descriptor")
    c.control_out((0, 5, 42, 0))
    need(c.regs[EPR + 0x4C] == 0x80 | 42, "address applied after the status stage")
    need(len(c.control_in((0x80, 6, 0x200, 0), 9)) == 9, "short config read")
    cfg = c.control_in((0x80, 6, 0x200, 0), 255)
    need(len(cfg) == 67 == struct.unpack_from("<H", cfg, 2)[0], "config descriptor length")
    i = 0
    while i < len(cfg):
        need(cfg[i] > 1, "descriptor chain")
        i += cfg[i]
    need(i == 67, "descriptor chain ends exactly")
    for n in range(3):
        s = c.control_in((0x80, 6, 0x300 + n, 0x409), 255)
        need(s[0] == len(s) and s[1] == 3, f"string {n}")
    need(dev[16] == 0 and c.control_in((0x80, 6, 0x303, 0x409), 255) is None, "no serial number, the shared ID requires it")
    need(c.control_in((0x80, 6, 0x600, 0), 10) is None, "unknown descriptor stalls")
    c.control_out((0, 9, 1, 0))
    c.control_out((0x21, 0x20, 0, 0), bytes([0, 0x96, 0, 0, 0, 0, 8]))
    need(c.control_in((0xA1, 0x21, 0, 0), 7)[1] == 0x96, "line coding round trip")
    c.control_out((0x21, 0x22, 3, 0))
    need(c.stage() == OFF and c.pa_out & 1 << 15, "power stage held in off, USB pull-up on")
    # the real chip swallows a SETUP that follows the previous status packet too quickly
    c.control_in((0x80, 6, 0x100, 0), 18)
    c.until(lambda: not c.epr[0] & 0x8000 and (c.epr[0] >> 12) & 3 == 3, "EP0 ready")
    c.out(0, struct.pack("<BBHHH", 0x80, 6, 0x100, 0, 18), True)
    c.epr[0] &= ~0x0800
    need(c.in_(0)[:2] == b"\x12\x01", "a swallowed SETUP is answered")
    c.out(0, b"")
    print("enumeration ok")

    c.out(1, b"info\n")
    line = c.text(rb"\n$")
    need("mhz=72 hse=1 flash_kb=128" in line, line)
    print(line.strip())
    c.out(1, b"re")
    c.run(5000)
    c.out(1, b"ad\r\n")
    line = c.text(rb"\n$")
    def current(total, col):
        return int((total - CAL[4 + col]) * 5000 / (CAL[col] - CAL[4 + col]))
    want = (f"vin_mv={9600 * 16384 // (CAL[2] - 100)} vout_mv={10400 * 16384 // CAL[3]} "
            f"iin_ma={current(8000, 0)} iout_ma={current(8800, 1)} temp=")
    need(want in line, f"{line} expected {want}")
    print(line.strip())
    c.frozen = True  # no time passes between clicks: a fast turn
    turn(c, 5)
    c.frozen = False
    press_left(c)
    c.out(1, b"read\n")
    line = c.text(rb"\n$")
    need(re.search(r"knob1=0 knob2=20 btn=1", line), line)
    need("set_mv=5410 set_ma=1000" in line, f"5 clicks up, 4 of them fast: {line}")
    release(c)
    for _ in range(3):  # the first press selects 0.1 V
        c.run(900000)
        turn(c, 1)
    need("set_mv=5710 set_ma=1000" in ask(c, "read"), "3 slow clicks raise it by 0.30 V")
    press_left(c)
    release(c)
    c.frozen = True
    turn(c, 2)
    c.frozen = False
    need("set_mv=7710 set_ma=1000" in ask(c, "read"), "then 1 V, not more when turned fast")
    turn(c, -2)
    press_left(c)
    release(c)
    c.run(900000)
    turn(c, 1)
    need("set_mv=5720 set_ma=1000" in ask(c, "read"), "back to fine steps")
    for bad in ("set 2000", "set 2000 100x", "set -2000 100", "set 9999999999 100", "set  2000 100"):
        need(ask(c, bad).startswith("error"), f"{bad!r} must be refused")
    need("set_mv=5720 set_ma=1000" in ask(c, "read"), "refused values change nothing")
    need(ask(c, "set 2340 250") == "ok", "set")
    need("set_mv=2340 set_ma=250" in ask(c, "read"), "set is stored")
    need(ask(c, "set 300 50") == "ok", "set near the minimum")
    c.frozen = True
    turn(c, -6)
    c.frozen = False
    need("set_mv=100 set_ma=50" in ask(c, "read"), "the knob stops at the minimum")
    need(ask(c, "set 2340 250") == "ok", "set")
    for state in (0xE0, 0xC0, 0xD0, 0xF0):  # A knob (PB4/PB5), one click down
        c.pb = state
        c.run(70000)
    need("set_mv=2340 set_ma=240" in ask(c, "read"), "the A knob changes only the current")
    c.pc_in = 0x2000  # PC14: output button
    c.run(3000000)
    c.save_png(sys.argv[1].rsplit("/", 1)[0] + "/screen-locked.png")
    c.pc_in = 0x6000
    c.run(30000000)
    c.save_png(sys.argv[1].rsplit("/", 1)[0] + "/screen.png")
    print("knob and button ok, screen saved")
    c.out(1, b"bogus\n")
    need(c.text(rb"\n$").startswith("error"), "unknown command")

    feeds = c.feeds
    c.out(1, b"dump\n")
    lines = c.text(rb"crc32 [0-9a-f]{8}\n$").splitlines()
    data = b"".join(bytes.fromhex(x.split()[1]) for x in lines[:-1])
    flash = bytes(c.mu.mem_read(0x08000000, 0x20000))
    need(data == flash, "dump equals flash")
    need(int(lines[-1].split()[1], 16) == zlib.crc32(flash), "dump CRC")
    need(c.feeds > feeds + 4000, "watchdog fed during the dump")
    print("dump ok, 131072 bytes, CRC ok")

    c.bus_reset()
    need(len(c.control_in((0x80, 6, 0x100, 0), 18)) == 18, "enumerates again after a bus reset")

    configure(c)
    for mv, off in ((9000, 1), (4300, 0), (23500, 0)):
        c.adc = lambda c, ch, mv=mv: raw_mv(2, mv) if ch == 2 else IDLE_ADC[ch]
        c.run(3000000)
        need(c.usbc.regs[0x16] == off and c.usbc.regs[0x13] == 2, f"USB-C port at {mv} mV input")
    c.power_button()
    c.until(lambda: not c.pa_out & 1 << 10, "the supply goes off after the sound", 40000)
    c.run(3000000)
    need(not c.pa_out & 1 << 10 and "on=0" in ask(c, "info"), "off stays off, USB still answers")
    need(c.usbc.regs[0x16] == 1, "the USB-C port goes off with the P200")
    before = values(c)["set_mv"]
    turn(c, 3)
    c.pc_in = 0x2000
    c.run(1500000)
    c.power_button()
    need(c.pa_out & 1 << 10 and "on=1" in ask(c, "info"), "the next press switches it on")
    v = values(c)
    need(v["set_mv"] == before and v["mode"] == "off" and c.is_off(), f"knob and button do nothing while it is off: {v}")
    c.pc_in = 0x6000
    c.run(1500000)
    c.pc15 = 1
    c.run(3000000)
    need("on=0" in ask(c, "info"), "holding the button toggles only once")
    c.pc15 = 0
    c.run(400000)
    c.power_button()
    print("power button ok")
    with open(sys.argv[1].replace(".elf", ".raw"), "rb") as f:
        raw = f.read()
    configure(c)
    test_output(c)
    test_settings_and_fan(image)
    test_sounds(image)
    test_update(c, raw)
    need(ask(c, "bootloader") == "ok", "bootloader command")
    c.until(lambda: c.resets, "bootloader command resets the chip")

    for a in c.writes:
        need(a not in (0x40022008, 0x4002201C, 0x40022020), "option bytes touched")
        need(not 0x40005800 <= a < 0x40005C00, "I2C2 written")
    print("safety checks ok")

    c = Chip(image, hse=False)
    c.until(lambda: EPR + 0x40 in c.regs and c.regs[EPR + 0x40] == 0, "USB start without crystal")
    print("ALL PASS")


if __name__ == "__main__":
    main()
