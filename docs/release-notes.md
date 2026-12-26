Unofficial open firmware for the **ToolkitRC P200 V2**. Please read the [README](https://github.com/Fexiven/toolkitrc-p200-firmware#readme) before installing.

> **Early release, use at your own risk.** Earlier versions were tested on one device, up to 57 W for a few seconds. The changes in this version have been tested in an emulator only. Long runs at high power, battery input and most protections have not been tested on real hardware. Do not leave it running unattended. Not for the first P200 (V1).

## New
- Short tones: high means on, low means off, two are a notice and three a fault. Volume 0 to 5 (`Sound` in the menu)
- The short circuit protection waits 0.5 seconds instead of 0.1, so that large capacitors and motors can start. Adjustable from 0.1 to 2 seconds, or off (`Short protection` in the menu)
- Clearer screen: labels for what the buttons do, the value that limits the output is orange, the graph shows its scale, and the energy stays visible after switching off
- Press **A** to choose the digit that the knobs change: 0.01, 0.1 or 1
- A short press of **A** closes the menu
- Tidier control panel that also fits on a phone screen, with a button that installs new versions
- Ramping down when switching off is no longer in the menu, but still in the control panel

## Fixed
- Turning the knobs while the P200 is switched off no longer changes the voltage and current
- Holding **V** while switching on no longer starts the output
- Switching off with the power button is no longer shown as a fault
- The control panel asks only once before raising the voltage
- Fast turns of the knobs are no longer lost while the P200 talks to its USB-C charging chip

**Updating from 0.3.0 or older:** saved settings go back to their defaults once, including 5 V and a 1 A limit. Check them before you connect anything.

| File | For |
|---|---|
| `p200-open.upga` | first installation, from the official firmware |
| `p200-open.raw` | updates, with the [control panel](https://fexiven.github.io/toolkitrc-p200-firmware/) or `p200.py` |
| `flash.sh` | first installation on Linux |
| `p200.py` | command line tool, also makes a backup of the calibration |

You can go back to the official firmware at any time.
