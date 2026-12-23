# USB ID

The firmware uses `16C0:27DD`, a [free ID](https://github.com/obdev/v-usb/blob/master/usbdrv/USB-IDs-for-free.txt) that
many serial devices share. It may be used without an own domain or e-mail address under these conditions:

- The device sends no serial number.
- It uses the standard driver of the operating system.
- Programs do not look for the device by themselves. The user chooses the port.

An ID of its own (`1209:5200`) is [requested](https://github.com/pidcodes/pidcodes.github.com/pull/1492).
