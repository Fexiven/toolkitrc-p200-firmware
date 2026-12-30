# Custom firmware for the photo tag (OnMicro OM6626)

A patch for the official firmware `EH_QD_XT_T015D004_6_V5.0.0_R30` of a small photo tag with a 1.54″ color E Ink
screen and Apple Find My or Google Find Hub. By its contents this is the Kodak SlideTag. It has nothing to do with
the P200 power supply in the rest of this repository.

> [!WARNING]
> Not tested on a real tag yet, only in an emulator. No automatic way back was found: if the new firmware does not
> start, the tag probably has to be opened and repaired over its debug pins (SWD). Use it at your own risk.

## What changes

- The slideshow can change the photo every 15 minutes up to 23 hours 45 minutes. The official firmware only knows days.
- The interval of a running slideshow can be changed without sending a photo again.

Whole days, Find My, Find Hub, the anti-stalking alerts and updates over Bluetooth stay as they are.

Every photo change uses power. At 15 minutes that is 96 changes a day instead of one, so expect the battery to last
much shorter. After a restart the current interval begins again.

## Build

Needs Python 3, `arm-none-eabi-gcc` and the official update package, which is not included.

```
python3 build.py official.zip custom.zip
```

Test it in the emulator, takes a few seconds:

```
pip install unicorn
python3 tests/emulate.py official.zip custom.zip
```

## Install

The tag uses the update protocol of Nordic Semiconductor, so an app like nRF Connect should be able to send
`custom.zip`. This has not been tried. The update goes to the half of the flash that is not in use. To go back,
install the official package the same way.

## Set the interval

```
pip install bleak
python3 slideshow.py 30m
python3 slideshow.py 6h
python3 slideshow.py off
```

For whole days use the official app. `off` stops the slideshow and keeps the photos.

## More

[How the firmware works](docs/firmware.md): flash layout, update package, Bluetooth protocol and patched places.
