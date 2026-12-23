# Open firmware for the ToolkitRC P200 V2

Unofficial, open source firmware for the ToolkitRC P200 V2 bench power supply, with control from the PC.
It installs over USB. You do not have to open the device, and you can go back to the official firmware.

<img src="docs/img/screen-main.png" width="240" alt="Main screen: 20.00 V, 5.00 A, 100 W, power limit active"> <img src="docs/img/screen-menu.png" width="240" alt="Settings menu">

<img src="docs/img/web-panel.png" width="600" alt="Control panel in the browser">

*Screens from the emulator and the panel with simulated values.*

> [!WARNING]
> This is an early release. It controls a power stage that can deliver 200 W, and a mistake in it can destroy the
> device or whatever is connected. Use it at your own risk and do not leave it running unattended. It is not made by
> or connected with ToolkitRC.

## Features

- 0.1–30 V and 0.01–10 A in steps of 0.01, above and below the input voltage
- Constant voltage, current limit and power limit (100 W with the AC module, 210 W with DC input)
- Brings the voltage down when switching off, so nothing is left on the terminals
- Quiet fan control without speed jumps
- Adjustable ramp speed, minimum input voltage and brightness, all saved
- Shows how long the output has been on and the energy it delivered
- [Control panel in the browser](https://fexiven.github.io/toolkitrc-p200-firmware/) with graph, CSV export and firmware updates, and a
  [command line tool](tools/p200.py)
- Updates over USB in seconds, without buttons or replugging

Not supported: the USB-C charging port (this firmware does not configure or monitor it), sounds, other languages.

### What has been tested

| | On a real P200 V2 | In the emulator |
|---|---|---|
| 1–30 V without load, AC module | ✅ | ✅ |
| Constant voltage and current limit | ✅ up to 57 W, for a few seconds | ✅ up to 10 A |
| Long runs at high power, heat | ❌ | ❌ |
| 100 W and 210 W limits | ❌ | ✅ |
| Battery or other DC source as input | ❌ | ✅ |
| Protections (overvoltage, short circuit, ...) | ❌ | ✅ |

Only the **V2** hardware is supported (official firmware 2.06 or later). Do not install it on the first P200.

## Install

You need a computer and a USB-A to USB-C data cable. There is no ready-made download yet, because the firmware still needs
its own [USB ID](#usb-id). Until then, [build it](#build): this creates `firmware/build/p200-open.upga` for the first
installation and `firmware/build/p200-open.raw` for updates. Also download the official firmware from
[ToolkitRC](https://download.toolkitrc.com/p200-v2/) first, so you can always go back.

1. Disconnect **everything** from the P200: AC, DC input and the output.
2. Copy the firmware to the P200:
   - **Linux:** start `sudo tools/flash.sh firmware/build/p200-open.upga`, then plug in USB. Do not mount the disk yourself.
   - **Windows** (not tested with this firmware): plug in USB. A drive named `Toolkit` appears. Rename the file to
     `app.upg` and copy it there, as with an official update.
3. Wait until the copy is finished, then unplug USB.
4. Plug in AC or USB and press the power button.

**No drive?** The P200 gives the computer less than half a second to connect after it gets power. Remove all power and
plug it in again, a few times if needed. On Linux this helps until the next restart:
`echo Y | sudo tee /sys/module/usbcore/parameters/old_scheme_first`

**The screen stays black?** Repeat the steps. The bootloader is not changed and always starts first.

macOS is not recommended: it writes extra files to USB drives, which can damage the copy.

### Backup (recommended)

Every P200 has its own factory calibration. Installing firmware does not touch it, but a copy is good to have:

```sh
pip install pyserial
python3 tools/p200.py dump backup.bin
```

This saves the whole flash memory, including the bootloader and the calibration. It only works while the open firmware is
running and the output is off. Do not publish the file, it contains code from ToolkitRC.

### Update

Once the open firmware is running, build the new version, open the [control panel](https://fexiven.github.io/toolkitrc-p200-firmware/), connect, choose
`firmware/build/p200-open.raw` and click *Install*. Or use the command line:

```sh
python3 tools/p200.py update
```

### Back to the official firmware

Do the same as in *Install*, with the official `app_eng.upga`. On Linux, `flash.sh` restarts the P200 into its
bootloader by itself.

## Use

| Control | Main screen | Menu |
|---|---|---|
| Knob **V** | voltage | change the value |
| Knob **A** | current limit | select a line |
| Left button | step size x1 / x10 | |
| Hold left button | open the menu | close the menu |
| Right button | output on / off | output on / off |
| Power button | on / off | on / off |

The top line shows what the output is doing: `CV` holds the voltage, `CC` the current limit, `CP` the power limit. If the
output switches itself off, the reason stays there in yellow.

The output needs AC or a DC input. USB alone only powers the screen and the controls.

**From the PC:** open the [control panel](https://fexiven.github.io/toolkitrc-p200-firmware/) in Chromium, Chrome or Edge and
click *Connect*. It talks to the P200 directly, no data leaves your computer. Or use
`python3 tools/p200.py --help`. On Linux your user needs access to serial ports, usually through the group `dialout`.
Closing the panel does **not** switch the output off, unplugging USB does if it was switched on from the PC.

## Build

```sh
nix develop -c make -C firmware test
```

Without Nix, install `arm-none-eabi-gcc`, `make` and `pip install -r requirements.txt`, then run
`make -C firmware test`. This builds the firmware and runs it in an emulator with a model of the power stage.

## Develop

- [`docs/hardware.md`](docs/hardware.md): pins, power stage, measurement
- [`docs/bootloader.md`](docs/bootloader.md): update format and how the bootloader behaves
- New setting: one line in the table in `firmware/settings.c`. It then appears in the menu and in the PC commands.
- New PC command: one function and one line in the table in `firmware/commands.c`.

Reports from other P200 V2 units are very welcome, especially about long runs and high power.

## USB ID

The firmware uses `1209:0001`, the [pid.codes](https://pid.codes/1209/0001/) ID for private testing. It is not unique
and must not be used in devices that are sold or passed on.

## License

[MIT](LICENSE). The official firmware is not part of this repository.

## Credits

The format of the update files was first published by
[MultiMote/toolkitrc-charger-re](https://github.com/MultiMote/toolkitrc-charger-re).
