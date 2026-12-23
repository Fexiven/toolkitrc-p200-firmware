#!/usr/bin/env python3
"""Talk to the P200 open firmware over USB serial.

p200.py info | read | watch | set VOLTS AMPS | on | off | config [NAME VALUE] | dump FILE
        update [FILE] | bootloader    [--port PORT]

update      installs firmware/build/p200-open.raw (or FILE) and waits for it to start
on, off      switches the output (needs AC or DC input power)
config       lists the settings as name=value:min:max:decimals, or changes one
dump         saves the whole flash, including the bootloader and the calibration of the unit
bootloader  restarts into the bootloader's USB disk mode, for flashing the official firmware
"""
import argparse
import contextlib
import math
import pathlib
import re
import sys
import time
import zlib

import serial
from serial.tools import list_ports


def find_ports():
    return [p.device for p in list_ports.comports() if (p.vid, p.pid) == (0x1209, 0x0001) and "P200" in (p.product or "")]


def find_port():
    ports = find_ports()
    if len(ports) != 1:
        sys.exit(f"found {len(ports)} P200 serial ports, need exactly one (or use --port)")
    return ports[0]


def ask(port, cmd):
    port.write(cmd.encode() + b"\n")
    line = port.readline().decode("ascii", "replace").strip()
    if not line:
        sys.exit("no answer")
    return line


def temperature(raw_sum):
    """NTC formula from docs/hardware.md, in degrees C."""
    mv = raw_sum / 8 * 3000 / 4096
    if not 0 < mv < 3000:
        return None
    return (845.77 - 249.4 * math.log(mv * 36000 / (5000 - mv) / 1000)) / 10


def reading(port):
    line = ask(port, "read")
    m = re.match(r"raw=([\d,]+)", line)
    temp = temperature(int(m[1].split(",")[4])) if m else None
    return line + (f" temp_c={temp:.1f}" if temp is not None else "")


def dump(port, path):
    port.write(b"dump\n")
    data = bytearray()
    while True:
        parts = port.readline().decode("ascii", "replace").split()
        if len(parts) != 2:
            sys.exit(f"dump broke off at {len(data)} bytes; nothing saved")
        if parts[0] == "crc32":
            break
        if int(parts[0], 16) != 0x08000000 + len(data):
            sys.exit(f"missing data at {len(data):#x}; nothing saved")
        data += bytes.fromhex(parts[1])
    if len(data) != 0x20000 or zlib.crc32(data) != int(parts[1], 16):
        sys.exit("size or CRC mismatch; nothing saved")
    try:
        with open(path, "xb") as f:
            f.write(data)
    except OSError as exc:
        sys.exit(f"cannot save {path}: {exc}")
    magic = int.from_bytes(data[0x880C:0x880E], "little")
    print(f"saved {len(data)} bytes to {path}, CRC ok, calibration magic {'ok' if magic == 0x5AC5 else hex(magic)}")


def expect_ok(port, cmd):
    answer = ask(port, cmd)
    if answer != "ok":
        sys.exit(f"device said: {answer!r}. The running firmware was not changed.")


def update(port, path):
    try:
        data = pathlib.Path(path).read_bytes()
    except OSError as exc:
        sys.exit(f"cannot read {path}: {exc}")
    data += b"\xff" * (-len(data) % 4)
    before = ask(port, "info")
    print("before:", before)
    expect_ok(port, f"ustart {len(data):x}")
    for off in range(0, len(data), 32):
        expect_ok(port, f"w {off:x} {data[off:off + 32].hex()}")
        print(f"\rsent {min(off + 32, len(data))}/{len(data)} bytes", end="", flush=True)
    print()
    expect_ok(port, f"uinstall {len(data):x} {zlib.crc32(data):08x}")
    port.close()
    print("installing, do not unplug")
    end = time.time() + 20
    time.sleep(1)
    while time.time() < end:
        time.sleep(0.5)
        found = find_ports()
        if found:
            try:
                with serial.Serial(found[0], timeout=3) as new:
                    print("after: ", ask(new, "info"))
                return
            except (OSError, serial.SerialException):
                continue
    sys.exit("the new firmware did not come back within 20 s")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=["info", "read", "watch", "set", "on", "off", "config", "dump", "update", "bootloader"])
    ap.add_argument("args", nargs="*", metavar="ARG")
    ap.add_argument("--port")
    a = ap.parse_args()
    allowed = {"set": (2,), "config": (0, 2), "dump": (1,), "update": (0, 1)}.get(a.command, (0,))
    if len(a.args) not in allowed:
        ap.error(f"wrong number of arguments for {a.command}")
    if a.command == "set":
        try:
            target = [round(float(x) * 1000) for x in a.args]
        except (ValueError, OverflowError):
            ap.error("set needs two numbers, for example: set 12.0 2.5")
    with serial.Serial(a.port or find_port(), timeout=3) as port:
        if a.command == "info":
            print(ask(port, "info"))
        elif a.command == "config":
            answer = ask(port, " ".join(["config", *a.args]))
            print(answer if a.args else answer.replace(" ", "\n"))
        elif a.command == "dump":
            dump(port, a.args[0])
        elif a.command in ("on", "off"):
            print(ask(port, a.command))
        elif a.command == "set":
            print(ask(port, f"set {target[0]} {target[1]}"))
        elif a.command == "update":
            default = pathlib.Path(__file__).resolve().parent.parent / "firmware/build/p200-open.raw"
            update(port, a.args[0] if a.args else default)
        elif a.command == "bootloader":
            print(ask(port, "bootloader"))
        else:
            print(reading(port))
            while a.command == "watch":
                time.sleep(0.5)
                print(reading(port), flush=True)


if __name__ == "__main__":
    with contextlib.suppress(KeyboardInterrupt):
        main()
