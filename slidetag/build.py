#!/usr/bin/env python3
"""Builds the custom update package from the official one.

usage: build.py official.zip custom.zip
"""
import binascii
import hashlib
import json
import pathlib
import struct
import subprocess
import sys
import tempfile
import zipfile

HERE = pathlib.Path(__file__).resolve().parent
STOCK_SHA256 = "947e679d4e7b4fd534a8217b14e86c7b5e34a9df01b04bcc5243822df02211bc"
BASE = 0x403000        # address of the first byte of firmware.bin
PATCH = 0x470810       # as in link.ld
SLOT_SIZE = 0x75800    # limit in the stock updater
NOP = b"\x00\xbf"
GCC = "arm-none-eabi-"


def branch(source, target, link):
    """Thumb-2 BL or B.W"""
    offset = target - (source + 4)
    assert offset % 2 == 0 and -(1 << 24) <= offset < 1 << 24
    sign = offset >> 24 & 1
    j1 = ~(offset >> 23 ^ sign) & 1
    j2 = ~(offset >> 22 ^ sign) & 1
    return struct.pack("<HH", 0xF000 | sign << 10 | offset >> 12 & 0x3FF,
                       (0xD000 if link else 0x9000) | j1 << 13 | j2 << 11 | offset >> 1 & 0x7FF)


def compile_hooks(folder):
    elf, raw = folder / "hooks.elf", folder / "hooks.bin"
    subprocess.run([GCC + "gcc", "-mcpu=cortex-m4", "-mthumb", "-Os", "-ffreestanding", "-nostdlib",
                    "-Wall", "-Wextra", "-Werror", "-Wl,--build-id=none,--no-warn-rwx-segments",
                    "-T", HERE / "patch/link.ld", HERE / "patch/hooks.S", HERE / "patch/hooks.c",
                    "-o", elf], check=True)
    subprocess.run([GCC + "objcopy", "-O", "binary", "-j", ".text", elf, raw], check=True)
    names = subprocess.run([GCC + "nm", elf], check=True, capture_output=True, text=True).stdout
    symbols = {p[2]: int(p[0], 16) & ~1 for p in map(str.split, names.splitlines()) if len(p) == 3}
    return raw.read_bytes(), symbols


def patch(stock):
    if hashlib.sha256(stock).hexdigest() != STOCK_SHA256:
        sys.exit("This is not the official firmware V5.0.0_R30 this patch was made for.")
    with tempfile.TemporaryDirectory() as folder:
        code, at = compile_hooks(pathlib.Path(folder))

    # address, stock bytes, new bytes
    changes = [
        # parser: cmp r7,#30 / bhi reject / b accept
        (0x44D592, "1e2fb3d803e0", branch(0x44D592, at["hook_parser"], False) + NOP),
        # mode change: cmp r3,#30 / it cs / movcs r3,#30
        (0x42D480, "1e2b28bf1e23", branch(0x42D480, at["hook_clamp"], True) + NOP),
        # slideshow start: r0 = seconds to midnight + (days - 1) * 86400
        (0x40B456, "40f2a320444303f044fe0f4900ebc410",
         b"\x20\x46" + branch(0x40B458, at["first_delay"], True) + NOP * 5),
        # slideshow timer: bl near_midnight
        (0x40B37E, "03f0d3fd", branch(0x40B37E, at["hook_near_midnight"], True)),
        # slideshow timer: ldr r1,=86400 / adr r2,text / muls r1,r0
        (0x40B398, "1a491ba24143", branch(0x40B398, at["hook_period"], True) + NOP),
    ]
    image = bytearray(stock)
    for address, old, new in changes:
        old, start = bytes.fromhex(old), address - BASE
        assert len(old) == len(new)
        if image[start:start + len(old)] != old:
            sys.exit(f"unexpected code at {address:#x}")
        image[start:start + len(old)] = new
    image += b"\xff" * (PATCH - BASE - len(image)) + code
    assert len(image) % 4 == 0 and len(image) <= SLOT_SIZE
    return bytes(image)


def init_packet(stock_packet, image):
    magic, kind, reserved, count, image_type, crc, version, size = struct.unpack("<IIHHHHII", stock_packet)
    assert (magic, count, image_type, version) == (0x01BFDF55, 1, 0, 0x6626A100)
    return struct.pack("<IIHHHHII", magic, kind, reserved, count, image_type,
                       binascii.crc_hqx(image, 0), version, len(image))


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with zipfile.ZipFile(sys.argv[1]) as package:
        manifest = package.read("manifest.json")
        names = json.loads(manifest)["manifest"]["application"]
        stock, packet = package.read(names["bin_file"]), package.read(names["dat_file"])
    image = patch(stock)
    with zipfile.ZipFile(sys.argv[2], "w", zipfile.ZIP_DEFLATED) as package:
        for name, data in (("manifest.json", manifest), (names["dat_file"], init_packet(packet, image)),
                           (names["bin_file"], image)):
            package.writestr(zipfile.ZipInfo(name), data, zipfile.ZIP_DEFLATED)
    print(f"{sys.argv[2]}: {len(image)} bytes, {len(image) - len(stock)} more than the official firmware")


if __name__ == "__main__":
    main()
