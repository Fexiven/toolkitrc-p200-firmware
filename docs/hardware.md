# Hardware of the P200 V2

Found by analysing the official firmware 2.07 and by tests on one unit, which was never opened. Entries marked *inferred*
are not confirmed.

## Chip

STM32F103 or compatible (inferred), 8 MHz crystal, 72 MHz, 128 KB flash, at least 17 KB RAM. Read protection is on, and
removing it erases the chip, including the calibration.

| Flash | Content |
|---|---|
| 0x08000000–0x08008FFF | bootloader, factory settings (0x08008600), calibration (0x08008800, different in every unit) |
| 0x08009000 | app, 44 KB |
| 0x08014000 | staging area for updates, 44 KB |
| 0x0801FC00 | saved settings |

Never write below 0x08009000. Only the first 12 KB are write protected.

## Pins

| Pin | Use |
|---|---|
| PA0, PA1, PA2, PA3 | ADC: input current, output current, input voltage, output voltage |
| PB0, PB1 | ADC: temperature (NTC), unknown |
| PA8, PB13 | input side of the power stage: upper, lower switch (TIM1 channel 1 and 1N) |
| PA9, PB14 | output side of the power stage: upper, lower switch (TIM1 channel 2 and 2N) |
| PB12 | enable of the power stage (inferred) |
| PA14 | low when running from the AC module |
| PB15 | high when running from the AC module, purpose unknown |
| PA10 | holds the main supply |
| PC15 | power button, high while pressed |
| PC13, PC14 | left and right button, low while pressed |
| PB4/PB5, PB6/PB7 | knob A, knob V, 4 steps per click |
| PA4, PA5, PA6, PA7, PB2 | screen: CS, clock, D/C, data, reset (ST7789, 240x240, SPI mode 3) |
| PB3 | backlight, TIM2 channel 2 |
| PB9 | fan, TIM4 channel 4 |
| PB8 | beeper without its own oscillator, TIM4 channel 3 (inferred: the official firmware toggles it at 0.7 to 6 kHz) |
| PB10, PB11 | I2C to the USB-C charging chip (SW35xx, inferred) at address 0x3C |
| PA11, PA12 | USB |
| PA15 | pull-up of USB D+: high = visible to the PC |

## Power stage

Four-switch buck-boost converter at 200 kHz, TIM1 with a period of 360 counts.

- **Off:** both upper switches open, both lower switches closed. This separates output and input. Hold this state all the
  time: if the switches are not driven, the output slowly rises to about 1 V.
- **Output below input:** the input side switches, the upper output switch stays closed.
- **Output above input:** the output side switches, the upper input switch stays closed.
- **Nearly equal:** the off-time stays at 25 counts and the period gets longer.
- An upper switch that stays closed opens for 25 counts every 5 ms to recharge its driver.

The timer adds **no dead time**, like the official firmware. The gate drivers have to prevent both switches of a side from
conducting together. Their type is unknown, so do not change the pattern without a good reason.

Ramping the output down moves the energy of the output capacitors back to the input. The AC module cannot absorb it, so the
input voltage may rise.

## Measurement

The ADC scans all channels with 239.5 cycles; values are sums of 8 samples. Calibration words at 0x08008800: I_in and
I_out at 5 A, V_in, V_out, zero of I_in, zero of I_out, and 0x5AC5 as a marker.

- mV = sum * 16384 / calibration
- mA = (sum - zero) * 5000 / (calibration - zero)
- Temperature in 0.1 °C = 845.77 - 249.4 * ln(R / 1000), with R = x * 36000 / (5000 - x) and x in mV (3.0 V reference)
