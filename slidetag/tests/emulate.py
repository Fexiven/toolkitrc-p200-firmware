#!/usr/bin/env python3
"""Runs the slideshow code and the updater of the official and the custom firmware in an emulator.

usage: emulate.py official.zip custom.zip

The hardware around that code (Bluetooth, timers, storage, screen) is replaced by recorders. This does not
start the whole firmware and says nothing about the radio, the screen or power use.
"""
import concurrent.futures
import binascii
import itertools
import pathlib
import struct
import sys
import traceback
import zipfile
import zlib

from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_MCLASS, UC_MODE_THUMB, UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2,
                               UC_ARM_REG_R3, UC_ARM_REG_R4, UC_ARM_REG_SP)

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent))
import slideshow  # noqa: E402

BASE, RAM, STACK, STOP = 0x403000, 0x20000000, 0x200124E0, 0x4F0000
EVENT, ROTATE, RESTORE = 0x44F254, 0x40B350, 0x42D264
SCRATCH = 0x20013000
RECEIVING, LAST_PACKAGE, PACKAGES = 0x20005FE8, 0x20005FF9, 0x2000F60E
CURRENT_SLOT, INTERVAL, REMAINING = 0x20004AB8, 0x20005FEB, 0x20006000
ROTATE_TIMER = 0x20006048
RTC = 0x4000C000
NOW = 1798000000    # 2026-12-23
DAY = 86400

# address: (name, arguments to record, result)
STUBS = {
    0x410130: (None, 0, 0),          # log
    0x40FFA4: (None, 0, 0),          # hex dump
    0x448C6E: ("notify", 2, 0),
    0x430E9C: ("timer", 4, 1),
    0x430C30: ("cancel", 1, 0),
    0x447400: ("save", 3, 0),
    0x447200: ("load", 3, 1),
    # updater
    0x448510: (None, 0, 0),          # stop advertising
    0x44AB78: ("boot record?", 3, 0),
    0x445E00: ("boot record", 4, 0),
    0x44AB54: ("flash read", 3, 0),
    0x44ABA8: ("flash write", 3, 0),
    0x44AB1C: ("flash erase", 2, 0),
    0x44AAFC: (None, 0, 0),
    0x44AAE8: (None, 0, 0),
    0x41F7BC: (None, 0, 0),
    0x41F9C8: ("driver read", 4, 0),
    0x41FAF0: ("driver write", 4, 0),
    0x41F844: ("driver erase", 3, 0),
    0x4471EC: ("forget", 1, 0),
    0x44CD30: ("erase package", 1, 0),
    0x42C47C: ("photo stored?", 1, 1),
    0x42D63C: ("next photo", 0, 0),
    0x42B910: ("delete photo", 1, 1),
    0x42AFB4: ("delete calendar", 1, 1),
    0x42B43C: ("delete countdown", 1, 1),
    0x42B8C8: ("delete all", 0, 1),
    0x42DD58: ("stop sound", 0, 0),
    0x409604: (None, 0, 0),
    0x40F23C: (None, 0, 0),
    0x44AA24: (None, 0, 0),          # updater
    0x439C84: (None, 0, 0),
    0x40E708: ("finish package", 0, 1),
    0x439B5A: (None, 0, SCRATCH + 0x800),    # malloc
    0x439B52: (None, 0, 0),          # free
    0x428064: (None, 0, 0),          # resets the history of the settings after an update
    0x439ED4: ("set clock", 1, 0),
}


class Firmware:
    def __init__(self, path):
        with zipfile.ZipFile(path) as package:
            image = self.image = package.read("firmware.bin")
            self.packet = package.read("firmware.dat")
        self.uc = uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        uc.mem_map(0x400000, 0x100000)
        uc.mem_write(BASE, image)
        uc.mem_map(RAM, 0x14000)
        uc.mem_map(0x200000, 0x14000)
        uc.mem_map(0x40000000, 0x100000)
        self.log = []
        self.photos = 1
        self.records = {}
        self.flash = bytearray(b"\xff" * 0x100000)
        self.running = 0x5000
        uc.reg_write(UC_ARM_REG_SP, STACK)
        uc.emu_start(0x4040CC | 1, 0x4040EA, count=5_000_000)    # unpacks the initial RAM
        assert uc.reg_read(UC_ARM_REG_PC) == 0x4040EA
        uc.mem_write(RAM, bytes(uc.mem_read(0x200000, 0x49C0)))
        self.put(0x20005ECF, 1)         # Bluetooth service is on
        self.put(0x20006E98, 0)         # connection 0
        self.fresh = bytes(uc.mem_read(RAM, 0x14000))
        for address in STUBS:
            uc.hook_add(UC_HOOK_CODE, self.stub, begin=address, end=address)

    def stub(self, uc, address, size, user):
        name, count, result = STUBS[address]
        args = [uc.reg_read(r) for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)[:count]]
        if name == "notify":
            data, length = struct.unpack("<II", uc.mem_read(args[1] + 4, 8))
            args = [bytes(uc.mem_read(data, length & 0xFFFF))]
        elif name == "photo stored?":
            result = self.photos
        elif name == "save":
            args = [args[0], bytes(uc.mem_read(args[2], args[1]))]
            self.records[args[0]] = args[1]
        elif name == "load":
            record = self.records.get(args[0])
            if record:
                assert len(record) <= int.from_bytes(uc.mem_read(args[1], 2), "little")
                uc.mem_write(args[1], struct.pack("<H", len(record)))
                uc.mem_write(args[2], record)
                result = 0
            name = None
        elif name == "boot record?":
            uc.mem_write(args[2], struct.pack("<I", self.running))
            name = None
        elif name == "flash read":
            length = int.from_bytes(uc.mem_read(args[1], 4), "little")
            uc.mem_write(args[2], bytes(self.flash[args[0]:args[0] + length]))
            name = None
        elif name == "flash write":
            self.program(args[0], bytes(uc.mem_read(args[2], args[1])))
            name = None
        elif name == "flash erase":
            self.flash[args[0]:args[0] + args[1]] = b"\xff" * args[1]
        elif name in ("driver read", "driver write"):
            length = int.from_bytes(uc.mem_read(uc.reg_read(UC_ARM_REG_SP), 4), "little")
            if name == "driver read":
                uc.mem_write(args[3], bytes(self.flash[args[2]:args[2] + length]))
            else:
                self.program(args[2], bytes(uc.mem_read(args[3], length)))
            name = None
        elif name == "driver erase":
            self.flash[args[2]:args[2] + 0x1000] = b"\xff" * 0x1000
            name = None
        elif name == "timer":
            args = [args[0], args[1], args[3]]
        if name:
            self.log.append((name, *args))
        uc.reg_write(UC_ARM_REG_R0, result)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    def program(self, address, data):
        old = int.from_bytes(self.flash[address:address + len(data)], "little")
        new = old & int.from_bytes(data, "little")          # flash can only clear bits
        self.flash[address:address + len(data)] = new.to_bytes(len(data), "little")

    def put(self, address, *data):
        self.uc.mem_write(address, bytes(data))

    def get(self, address, size=1):
        return int.from_bytes(self.uc.mem_read(address, size), "little")

    def reset(self, now=NOW):
        self.uc.mem_write(RAM, self.fresh)
        self.uc.mem_write(RTC, bytes(0x100))
        self.uc.mem_write(RTC + 4, struct.pack("<I", now + 8 * 3600))    # the clock runs on UTC+8
        self.log = []

    def call(self, address, *args, seconds=5):
        uc = self.uc
        uc.reg_write(UC_ARM_REG_SP, STACK)
        uc.reg_write(UC_ARM_REG_LR, STOP | 1)
        for register, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2), args):
            uc.reg_write(register, value)
        uc.reg_write(UC_ARM_REG_R4, 0x5AFE5AFE)
        try:
            uc.emu_start(address | 1, STOP, timeout=seconds * 1_000_000)
        except UcError as error:
            raise AssertionError(f"{error} at {uc.reg_read(UC_ARM_REG_PC):#x}") from error
        assert uc.reg_read(UC_ARM_REG_PC) == STOP, f"stuck at {uc.reg_read(UC_ARM_REG_PC):#x}"
        assert uc.reg_read(UC_ARM_REG_SP) == STACK and uc.reg_read(UC_ARM_REG_R4) == 0x5AFE5AFE

    def photo_sent(self):
        """The state right before the command that ends a photo transfer."""
        self.put(LAST_PACKAGE, 1)
        self.put(PACKAGES, 1)

    def receive(self, packet):
        """A Bluetooth write to the command characteristic."""
        self.put(SCRATCH + 0x40, *packet)
        handle = self.get(0x20005ED6, 2) + 2
        self.uc.mem_write(SCRATCH, struct.pack("<BxxxHxxIH", 0, handle, SCRATCH + 0x40, len(packet)))
        self.call(EVENT, 0x205, SCRATCH)

    def outcome(self):
        # everything except the stack and the scratch area
        return self.log, bytes(self.uc.mem_read(RAM + 0x49C0, 0xC000))

    def named(self, name):
        return [entry[1:] for entry in self.log if entry[0] == name]


def command(mode, action, index, interval, now=NOW, target=0):
    body = struct.pack(">BBBBBII", 0x1B, mode, action, index, interval, now, target)
    return b"XTE\x01" + bytes([len(body) + 6, sum(body) & 255]) + body


OK, REFUSED = b"XTE\x04\x08\x1a\x1b\xff", b"XTE\x04\x08\x83\x1b\x68"


def compare(job):
    """Commands with the stock meaning do exactly the same in both firmwares."""
    official, custom, mode = job
    pair = [Firmware(official), Firmware(custom)]
    count = accepted = started = 0
    for action, index, interval, busy, photos in itertools.product(
            range(7), (0, 1, 6, 7, 12, 13), (0, 1, 2, 7, 29, 30, 31, 32, 127), (0, 1, 2), (0, 1)):
        packet = command(mode, action, index, interval)
        results = []
        for firmware in pair:
            firmware.reset()
            firmware.photos = photos
            if busy == 1:
                firmware.put(RECEIVING, 1)      # photo is not complete
            elif busy == 2:
                firmware.photo_sent()
            firmware.receive(packet)
            results.append(firmware.outcome())
        assert results[0] == results[1], f"differs: {packet.hex()} busy={busy}"
        count += 1
        accepted += (OK,) in pair[0].named("notify")
        started += bool(pair[0].named("timer"))
    assert bool(accepted) == (1 <= mode <= 5) and (started or not 3 <= mode <= 5)
    return f"mode {mode}: {count} commands behave the same, {accepted} accepted, {started} start a timer"


def start_and_timer(job):
    """The stored day interval, the timer and the restart after a reboot are the same as well."""
    official, custom, _ = job
    pair = [Firmware(official), Firmware(custom)]
    times = [NOW, NOW - NOW % DAY + 57599, NOW - NOW % DAY + 57570, NOW - NOW % DAY + 57600]    # around midnight UTC+8
    count = 0
    for now, days, remaining, slot in itertools.product(times, range(1, 31), (0, 1, 3600, 90000), (0, 11)):
        results = []
        for firmware in pair:
            firmware.reset(now)
            firmware.put(INTERVAL, days)
            firmware.put(CURRENT_SLOT, slot)
            firmware.uc.mem_write(REMAINING, struct.pack("<I", remaining))
            firmware.call(ROTATE)
            first = firmware.outcome()
            firmware.reset(now)
            firmware.photo_sent()
            firmware.receive(command(3, 2, slot + 1, days, now))
            started = firmware.outcome()
            firmware.reset(now)
            firmware.call(RESTORE)
            assert firmware.named("timer") and firmware.get(INTERVAL) == days
            results.append((first, started, firmware.outcome()))
        assert results[0] == results[1], f"differs: {days} days, now {now}"
        count += 1
    return f"days: timer, start and restart behave the same in {count} states"


def update(job):
    """The stock updater installs the custom package and the custom one goes back, in both slots."""
    official, custom, case = job
    stock, firmware = Firmware(official), Firmware(custom)
    updater, package = (stock, firmware) if case < 2 else (firmware, stock)
    slot, other = (0x7A000, 0x4000) if case % 2 else (0x4000, 0x7A000)
    image = package.image
    updater.reset()
    updater.running = other + 0x1000
    updater.flash = bytearray(b"\xa5" * 0x100000)
    send(updater, package.packet, image)
    assert updater.flash[slot:slot + len(image)] == image
    assert updater.flash[0xF9000:0xF9800] == image[:0x800]
    app = image[0x1000:]
    assert updater.named("boot record") == [(0x60, slot + 0x1000, len(app), binascii.crc_hqx(app, 0))]
    # nothing else was touched, the running firmware least of all
    assert updater.flash[other:other + 0x75800] == b"\xa5" * 0x75800
    assert updater.named("flash erase") == [(slot, len(image))]
    return f"update: {'to custom' if case < 2 else 'back to official'}, slot {'B' if case % 2 else 'A'}"


def damaged_update(job):
    """A transfer that was damaged in flash is not activated."""
    official, custom, _ = job
    stock, firmware = Firmware(official), Firmware(custom)
    stock.reset()
    send(stock, firmware.packet, firmware.image, damage=True)
    assert not stock.named("boot record")
    return "update: damaged transfer refused"


def send(firmware, packet, image, damage=False):
    """What an update app does, with the package cut into Bluetooth writes."""
    def control(*data, status=1):
        firmware.put(SCRATCH, *data)
        firmware.uc.mem_write(SCRATCH + 0x100, bytes(0x20))
        firmware.call(0x41A558, SCRATCH, len(data), SCRATCH + 0x100, seconds=60)
        reply = bytes(firmware.uc.mem_read(SCRATCH + 0x100, 0x20))
        assert reply[3] == status, f"command {bytes(data).hex()} answered {reply[:4].hex()}"
        return reply

    for kind, data in ((1, packet), (2, image)):
        control(6, kind)
        control(1, kind, *struct.pack("<I", len(data)))
        control(2, 0, 0)
        for start in range(0, len(data), 244):
            piece = data[start:start + 244]
            firmware.uc.mem_write(SCRATCH, piece)
            firmware.call(0x41ACD0, SCRATCH, len(piece), SCRATCH + 0x100)
        assert struct.unpack_from("<II", control(3), 4) == (len(data), zlib.crc32(data))
        if damage and kind == 2:
            firmware.flash[0x7A000 + 0x6D820] ^= 1      # inside the new code
        control(4, status=4 if damage and kind == 2 else 1)


def new_intervals(job):
    official, custom, _ = job
    stock, firmware = Firmware(official), Firmware(custom)

    for steps in range(1, 96):
        value = 0x80 + steps
        stock.reset()
        stock.receive(command(3, 2, 4, value))
        assert stock.named("notify") == [(REFUSED,)] and not stock.named("timer")

        # after sending a photo, as the official app does for days
        firmware.reset()
        firmware.photo_sent()
        firmware.receive(command(3, 2, 4, value))
        assert firmware.named("notify") == [(OK,)] and firmware.get(INTERVAL) == value
        check_wait(firmware, steps * 900)

        # without sending a photo
        firmware.reset()
        firmware.receive(command(3, 2, 4, value))
        assert firmware.get(CURRENT_SLOT) == 3 and firmware.get(INTERVAL) == value
        assert firmware.named("notify") == [(OK,)] and firmware.named("set clock") == [(NOW,)]
        seconds = steps * 900
        check_wait(firmware, seconds)

        # every following photo
        for _ in range(2):
            firmware.log = []
            firmware.uc.mem_write(REMAINING, bytes(4))
            firmware.call(ROTATE)
            assert firmware.log[0] == ("next photo",)
            check_wait(firmware, seconds)

        # after a restart
        firmware.reset()
        firmware.call(RESTORE)
        assert firmware.get(CURRENT_SLOT) == 3 and firmware.get(INTERVAL) == value
        check_wait(firmware, seconds)

    # just before midnight the timer must not wait for midnight
    firmware.reset(NOW - NOW % DAY + 57570)
    firmware.put(INTERVAL, 0x81)
    firmware.call(ROTATE)
    assert firmware.named("next photo") == [()]
    check_wait(firmware, 900)

    # index 0 means the current photo, time 0 means keep the clock
    firmware.reset()
    firmware.put(CURRENT_SLOT, 7)
    firmware.receive(command(3, 2, 0, 0x84, now=0))
    assert firmware.get(CURRENT_SLOT) == 7
    assert firmware.named("set clock") == [(NOW,)]
    check_wait(firmware, 3600)

    # the packets of the tool, one after the other
    firmware.reset()
    firmware.put(CURRENT_SLOT, 7)
    for text, value, seconds in (("15m", 0x81, 900), ("6h", 0x98, 21600), ("1425m", 0xDF, 85500), ("off", 0, 0)):
        firmware.log = []
        firmware.receive(slideshow.packet(slideshow.interval(text)))
        assert firmware.named("notify") == [(slideshow.ACCEPTED,)]
        assert firmware.get(CURRENT_SLOT) == 7 and firmware.get(INTERVAL) == value
        assert firmware.named("set clock") == [(NOW,)]
        assert not any("delete" in entry[0] for entry in firmware.log)
        if seconds:
            check_wait(firmware, seconds)
    assert not firmware.named("timer") and firmware.get(REMAINING, 4) == 0
    firmware.reset()
    firmware.call(RESTORE)
    assert not firmware.named("timer")

    # refused
    for packet in (command(3, 3, 4, 0x80), command(3, 2, 4, 0xE0), command(3, 2, 4, 0xFF),
                   command(3, 2, 13, 0x81), command(2, 2, 4, 0x81), command(1, 2, 0, 0x81)):
        firmware.reset()
        firmware.receive(packet)
        assert firmware.named("notify") == [(REFUSED,)] and not firmware.named("timer"), packet.hex()
    firmware.reset()
    firmware.receive(command(3, 2, 4, 0x81)[:-1] + b"\x01")     # wrong checksum
    assert firmware.named("notify") == [(REFUSED,)]
    return "new: 95 intervals, restart, midnight, current photo, stop and refusals are right"


def check_wait(firmware, seconds):
    """The stock timer splits long waits into hours."""
    first = min(seconds, 3600)
    timers = [timer for timer in firmware.named("timer") if timer[0] == ROTATE_TIMER]
    assert timers[-1] == (ROTATE_TIMER, first * 1000, ROTATE | 1)
    assert firmware.get(REMAINING, 4) == seconds - first


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    files = sys.argv[1:]
    jobs = [(test, (*files, 0)) for test in (new_intervals, start_and_timer, damaged_update)]
    jobs += [(update, (*files, case)) for case in range(4)]
    jobs += [(compare, (*files, mode)) for mode in range(7)]
    failed = False
    with concurrent.futures.ProcessPoolExecutor() as pool:
        for future in [pool.submit(function, job) for function, job in jobs]:
            try:
                print("ok  ", future.result(), flush=True)
            except AssertionError as error:
                failed = True
                print("FAIL", error or "assertion", flush=True)
                traceback.print_exception(error)
    sys.exit(failed)


if __name__ == "__main__":
    main()
