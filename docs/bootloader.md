# Bootloader and update files

## Update file (.upga)

`SWVVP200`, length (32 bit, little endian), 4 zero bytes, 16 byte IV, then the image encrypted with AES-128-CBC and padded
with zeros. The key is the ASCII text `swvvswvvswvvswvv`. There is no signature and no checksum. The image starts at
0x08009000 with the vector table. `tools/upga.py` packs and unpacks these files.

## Behaviour

- It runs first after every reset, no matter which app is installed.
- It starts USB and waits about 400 ms. If the PC has configured the device by then, it stays in disk mode until the power
  is removed. Otherwise it starts the app, if the stack pointer at 0x08009000 looks valid.
- The disk (`0483:572a`, 128 KB, FAT12, label TOOLKIT) is not a real one. Sectors 0-9 are kept in RAM, the rest only
  accepts an update.
- A sector that starts with `SWVVP200` begins an update: 88 KB from 0x08009000 are erased at once. From then on **every**
  write to sector 10 or higher is taken as the next part of the file. Sector numbers, the file name and the file system are
  ignored, so any additional write during the copy damages the app.
- It erases and writes only the app area. Settings of the official firmware and the calibration are kept.

## Updates of the open firmware

`tools/p200.py update` does not use the bootloader. It sends the image over USB serial into the staging area, the device
checks its CRC and vector table, copies it over the app with code running from RAM and starts it directly. A power cut
during the copy (about a second) leaves a broken app, which the bootloader can replace.
