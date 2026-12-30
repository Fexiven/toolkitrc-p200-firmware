#!/usr/bin/env python3
"""Sets how often the photo tag changes the photo. Needs the custom firmware and a computer with Bluetooth.

usage: slideshow.py 15m | 30m | 6h | ... | off

From 15 minutes to 23 hours 45 minutes in steps of 15 minutes. For whole days use the official app.
Uses the photos that are already on the tag. Close the app first, the tag takes one connection at a time.
"""
import asyncio
import re
import struct
import sys

COMMANDS = "00002760-08c2-11e1-9073-0e8ac72e0001"
ANSWERS = "00002760-08c2-11e1-9073-0e8ac72e0002"
NAME = "MS01"
ACCEPTED = b"XTE\x04\x08\x1a\x1b\xff"


def interval(text):
    """The interval byte of the command."""
    if text == "off":
        return 0x80
    match = re.fullmatch(r"(\d+)([mh])", text)
    if not match:
        raise ValueError(f"{text}: write it like 15m, 6h or off")
    minutes = int(match[1]) * (60 if match[2] == "h" else 1)
    if minutes % 15 or not 15 <= minutes <= 95 * 15:
        raise ValueError(f"{text}: only 15 minutes to 23 hours 45 minutes in steps of 15 minutes")
    return 0x80 + minutes // 15


def packet(value):
    # slideshow, change settings, current photo, interval, keep the clock, no target date
    body = struct.pack(">BBBBBII", 0x1B, 3, 2, 0, value, 0, 0)
    return b"XTE\x01" + bytes([6 + len(body), sum(body) & 0xFF]) + body


async def send(value):
    from bleak import BleakClient, BleakScanner

    device = await BleakScanner.find_device_by_filter(
        lambda device, data: (data.local_name or device.name or "").startswith(NAME), timeout=30)
    if not device:
        sys.exit("No tag found.")
    answer = asyncio.get_running_loop().create_future()

    def received(_, data):
        if data[:4] == ACCEPTED[:4] and data[6:7] == b"\x1b" and not answer.done():
            answer.set_result(bytes(data))

    async with BleakClient(device) as client:
        await client.start_notify(ANSWERS, received)
        await client.write_gatt_char(COMMANDS, packet(value), response=False)
        try:
            reply = await asyncio.wait_for(answer, 10)
        except asyncio.TimeoutError:
            sys.exit("The tag did not answer.")
    if reply != ACCEPTED:
        sys.exit("The tag refused it. Is the custom firmware installed?")
    print("Done.")


def main():
    if len(sys.argv) != 2 or sys.argv[1] in ("-h", "--help"):
        sys.exit(__doc__)
    try:
        value = interval(sys.argv[1])
    except ValueError as error:
        sys.exit(str(error))
    asyncio.run(send(value))


if __name__ == "__main__":
    main()
