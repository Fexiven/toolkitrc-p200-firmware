#!/usr/bin/env python3
"""Unpack, pack and check ToolkitRC P200 update files (.upga). Needs pycryptodome.

    upga.py unpack IN.upga OUT.bin
    upga.py pack IN.bin OUT.upga
    upga.py verify IN.upga

The format is described in docs/bootloader.md and was first published by
https://github.com/MultiMote/toolkitrc-charger-re
"""
import hashlib
import pathlib
import struct
import sys

from Crypto.Cipher import AES

KEY = b"swvv" * 4
MAGIC = b"SWVVP200"
BASE = 0x08009000
HEADER = 32


def cipher(iv):
    return AES.new(KEY, AES.MODE_CBC, iv)


def unpack(data):
    """Return the image and the IV."""
    if data[:8] != MAGIC:
        sys.exit("this is not a P200 update file")
    size, iv, body = struct.unpack_from("<I", data, 8)[0], data[16:HEADER], data[HEADER:]
    if len(body) != (size + 15) & ~15:
        sys.exit("the file is incomplete or damaged")
    return cipher(iv).decrypt(body)[:size], iv


def pack(image, iv):
    padded = image + bytes(-len(image) % 16)
    return MAGIC + struct.pack("<II", len(image), 0) + iv + cipher(iv).encrypt(padded)


def check(image):
    """The file format has no checksum, so refuse images that cannot start."""
    stack, reset = struct.unpack_from("<II", image)
    if not (0x20000000 < stack <= 0x20005000 and reset & 1 and BASE <= reset < BASE + len(image)):
        sys.exit(f"not a P200 image: stack {stack:#x}, start {reset:#x}")


def main(args):
    if [len(args), *args[:1]] not in ([3, "unpack"], [3, "pack"], [2, "verify"]):
        sys.exit(__doc__)
    try:
        data = pathlib.Path(args[1]).read_bytes()
        if args[0] == "pack":
            check(data)
            # an IV taken from the content gives the same file for the same image
            pathlib.Path(args[2]).write_bytes(pack(data, hashlib.sha256(data).digest()[:16]))
            return
        image, iv = unpack(data)
        check(image)
        if args[0] == "unpack":
            pathlib.Path(args[2]).write_bytes(image)
        elif pack(image, iv) != data:
            sys.exit("the header has unknown contents")
        print(f"ok, {len(image)} bytes")
    except OSError as exc:
        sys.exit(str(exc))


if __name__ == "__main__":
    main(sys.argv[1:])
