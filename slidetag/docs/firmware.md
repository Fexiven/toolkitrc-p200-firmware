# How the official firmware works

Version `EH_QD_XT_T015D004_6_V5.0.0_R30`, read from the update package with Ghidra and Zword. Nothing here was measured
on a tag. Addresses are those in the running firmware.

## Hardware

- OnMicro OM6626, Cortex-M4 with Bluetooth and 1 MB flash
- Screen with 240 × 240 pixels. Two controllers are supported, told apart by the ID read with command `0x70`
- External flash for the photos, 32 KB each
- Motion sensor and buzzer, used by Find My and Find Hub

## Flash

| Offset | Content |
| --- | --- |
| `0x001000` | Boot record with address, size and CRC of the active firmware, second copy at `0x002000` |
| `0x003000` | Factory calibration of the unit, never erase |
| `0x004000` | Firmware slot A, up to `0x75800` bytes |
| `0x07A000` | Firmware slot B, up to `0x75800` bytes |
| `0x0CC000` | Old buffer for photo packages, **inside slot B**. Not used for photos 1 to 12 |
| `0x0F9000` | Copy of the configuration block |
| `0x0FA000` | Google and product data |

The active slot is always visible at `0x403000`: first 4 KB with the configuration, then the vectors at `0x404000`.
Bytes 4 to 7 of the configuration are the CRC-32 of bytes 8 to 2047.

## Update package

A zip in the format of Nordic Semiconductor. `firmware.dat`, all little endian:

| Bytes | Content |
| --- | --- |
| 0–3 | `0x01BFDF55` |
| 4–7 | 6 |
| 8–9 | 0 |
| 10–11 | Number of images, 1 |
| 12–13 | Type, 0 = application |
| 14–15 | CRC-16 (XMODEM) of `firmware.bin` |
| 16–19 | `0x6626A100`, must match |
| 20–23 | Size of `firmware.bin` |

The updater checks the first number, the version, the size and the CRC-32 of the transfer. No signature check was found.
It writes to the slot that is not in use, copies the configuration, calculates the CRC and changes the boot record.
What the chip does with firmware that does not start is unknown.

## Bluetooth

The tag is called `MS01` or `MS01-Find My`. Service `00002760-08c2-11e1-9073-0e8ac72e1001`:

- `…0e8ac72e0001` takes commands and photos (write without response)
- `…0e8ac72e0002` sends the answers (notify)

Command: `58 54 45 01`, total length, sum of all bytes after this one, command number, data.
Answer: `58 54 45 04 08`, sum, command number, `FF` (done) or `68` (refused).

| Command | Use |
| --- | --- |
| `01` | Start a photo |
| `07` | Set the clock |
| `1A` | Finish, returns device data |
| `1B` | Mode, see below |
| `1C` | Order of the photos: 0 = one after the other, 1 = random |
| `20` | Restart after a number of seconds |

Data of `1B`, numbers with the highest byte first:

| Byte | Content |
| --- | --- |
| 7 | Mode: 2 = one photo, 3 = slideshow, 4 = calendar, 5 = countdown |
| 8 | Action. **3, 4 and 5 delete stored photos** |
| 9 | Photo, 1 to 12 |
| 10 | Slideshow interval in days, 1 to 30 |
| 11–14 | Current time (Unix) |
| 15–18 | Target date of the countdown |

Photos are sent in packages of up to 1220 bytes with type `02` in byte 3, at most 24 per photo, optionally compressed.
Unpacked a photo has 28800 bytes, row by row with 4 bits per pixel, the left pixel in the upper half. 1 is white.
The other colors and the compression are not worked out.

Always start a photo with command `01` and a number from 1 to 12. Without it, packages can end up in the old buffer and
overwrite the firmware in slot B. The official firmware has this problem too.

## Patch

Five places jump to new code behind the end of the official firmware (`0x470810`). It needs no RAM.

| Address | Official | New |
| --- | --- | --- |
| `0x44D592` | refuses intervals above 30 | accepts `0x81` to `0xDF` as 15-minute steps, `0x80` as off |
| `0x42D480` | limits the interval to 30 | leaves the new values alone |
| `0x40B456` | first change at midnight | new values count from now |
| `0x40B37E` | waits if the timer ends just before midnight | only for days |
| `0x40B398` | next change after days | next change after 15-minute steps |

With the new values, photo 0 means the current photo and time 0 keeps the clock.

## Not worked out

Pins, the meaning of most configuration bytes, the start-up sequence of the screen, and the boot code in the chip, which
is not part of the package.
