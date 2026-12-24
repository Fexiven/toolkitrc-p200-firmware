# Open firmware for the ToolkitRC P200 V2

Unofficial, open source firmware for the ToolkitRC P200 V2 bench power supply, with control from the PC.
It installs over USB. You do not have to open the device, and you can go back to the official firmware.

<img src="docs/img/screen-main.png" width="240" alt="Main screen: 24 V, 1.07 A, output on, with a graph of voltage and current"> <img src="docs/img/screen-limit.png" width="240" alt="Main screen while the current limit holds 2 A"> <img src="docs/img/screen-menu.png" width="240" alt="Settings menu">

<img src="docs/img/web-panel.png" width="740" alt="Control panel in the browser">

*Screens from the emulator and the panel with simulated values.*

> [!WARNING]
> This is an early release. It controls a power stage that can deliver 200 W, and a mistake in it can destroy the
> device or whatever is connected. Use it at your own risk and do not leave it running unattended. It is not made by
> or connected with ToolkitRC.

## Features

- 0.1–30 V and 0.01–10 A in steps of 0.01, above and below the input voltage
- Constant voltage, current limit and power limit (100 W with the AC module, 210 W with DC input)
- Brings the voltage down when switching off, so nothing is left on the terminals
- USB-C charging port: shows voltage and power in the menu and counts it towards the 100 W of the AC module
- Switches off on a short circuit after 0.1 seconds (can be turned off in the menu)
- Quiet fan control without speed jumps
- Adjustable ramp speed, minimum input voltage and brightness, all saved
- Shows how long the output has been on and the energy it delivered
- [Control panel in the browser](https://fexiven.github.io/toolkitrc-p200-firmware/) with graph, CSV export and firmware updates, and a
  [command line tool](tools/p200.py)
- Updates over USB in seconds, without buttons or replugging

Not supported: sounds, other languages.

### What has been tested

| | On a real P200 V2 | In the emulator |
|---|---|---|
| 1–30 V without load, AC module | ✅ | ✅ |
| Constant voltage and current limit | ✅ up to 57 W, for a few seconds | ✅ up to 10 A |
| Long runs at high power, heat | ❌ | ❌ |
| 100 W and 210 W limits | ❌ | ✅ |
| Battery or other DC source as input | ❌ | ✅ |
| Switching off on a short circuit | ✅ at 5 V | ✅ |
| USB-C charging display | ✅ with one power bank, 20 V | ✅ |
| Other protections (overvoltage, overcurrent, ...) | ❌ | ✅ |

Only the **V2** hardware is supported (official firmware 2.06 or later). Do not install it on the first P200.

## Install

You need a computer and a USB-A to USB-C data cable. Download `p200-open.upga` and, for Linux, `flash.sh` from the
[releases](https://github.com/Fexiven/toolkitrc-p200-firmware/releases). Also download the official firmware from
[ToolkitRC](https://download.toolkitrc.com/p200-v2/) first, so you can always go back.

1. Disconnect **everything** from the P200: AC, DC input and the output.
2. Copy the firmware to the P200:
   - **Linux:** install `mtools`, start `sudo sh flash.sh p200-open.upga`, then plug in USB. Do not mount
     the disk yourself.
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

Every P200 has its own factory calibration. Installing firmware does not touch it, but a copy is good to have. Get
`p200.py` from the release. Without `--port` it lists the serial ports.

```sh
pip install pyserial
python3 p200.py --port /dev/ttyACM0 dump backup.bin
```

This saves the whole flash memory, including the bootloader and the calibration. It only works while the open firmware is
running and the output is off. Do not publish the file, it contains code from ToolkitRC.

### Update

Download `p200-open.raw` from the [releases](https://github.com/Fexiven/toolkitrc-p200-firmware/releases), open the
[control panel](https://fexiven.github.io/toolkitrc-p200-firmware/), connect, choose the file and click *Install*. Or use
the command line:

```sh
python3 p200.py --port /dev/ttyACM0 update p200-open.raw
```

### Back to the official firmware

Do the same as in *Install*, with the official `app_eng.upga`. On Linux, `flash.sh --port /dev/ttyACM0 app_eng.upga`
restarts the P200 into its bootloader by itself.

## Use

| Control | Main screen | Menu |
|---|---|---|
| Turn **A** | current limit | select a line |
| Press **A** | step size x1 / x10, the digit it changes is underlined | |
| Hold **A** | open the menu | close the menu |
| Turn **V** | voltage | change the value |
| Press **V** | output on / off | output off |
| Power button | on / off | on / off |

The label at the top left shows the state: **On**, **Off**, **Limit A** (holding the current limit) or **Limit W** (holding
the power limit). A red **Off** means that the output switched itself off, with the reason below. The USB symbol at
the bottom appears when a PC is connected (blue), or with the power in watts when a device is charging (green). The menu
has more details about the port. The graph shows the last two minutes, voltage above current, each scaled to its highest value.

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
- [`docs/usb-id.md`](docs/usb-id.md): the shared USB ID and its conditions
- New setting: one line in the table in `firmware/settings.c`. It then appears in the menu and in the PC commands.
- New PC command: one function and one line in the table in `firmware/commands.c`.

Reports from other P200 V2 units are very welcome, especially about long runs and high power.

## License

[MIT](LICENSE). The official firmware is not part of this repository.

## Credits

The format of the update files was first published by
[MultiMote/toolkitrc-charger-re](https://github.com/MultiMote/toolkitrc-charger-re).
