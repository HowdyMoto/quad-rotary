# Quad Rotary

A USB HID game controller firmware for the **Adafruit QT Py M0** (SAMD21) driving
**four Adafruit I2C rotary encoder breakouts** ([PID 4991](https://www.adafruit.com/product/4991))
chained over STEMMA QT.

The device enumerates as a **12-button gamepad** (no axes). Every detent of
rotation fires a momentary button *click*, and each encoder's push switch acts
as a normal held button:

| Encoder | I2C address | CW turn | CCW turn | Push |
| ------- | ----------- | ------- | -------- | ---- |
| 0 | `0x36` | Button 1 | Button 2 | Button 3 |
| 1 | `0x37` | Button 4 | Button 5 | Button 6 |
| 2 | `0x38` | Button 7 | Button 8 | Button 9 |
| 3 | `0x3A` | Button 10 | Button 11 | Button 12 |

## Features

- **Turns as clicks, not an axis.** Each rotation detent emits a short button
  press, with a small per-button queue so fast spins still register every step.
- **Onboard NeoPixel feedback.** Each breakout's LED shows a per-knob base color
  (dim at rest), flashes bright on rotation, and turns white while pressed. On
  boot all LEDs sweep through the color wheel (RGB cycle).
- **Hot-pluggable.** The firmware continually probes the I2C bus, so an encoder
  connected while running comes online within ~1s (with a welcome LED flash),
  and an unplugged one has its buttons released automatically — no reset needed.
- **Per-encoder direction invert** for knobs mounted upside-down.

## Hardware

- 1× [Adafruit QT Py M0](https://www.adafruit.com/product/4600) (SAMD21)
- 4× [Adafruit I2C QT Rotary Encoder breakout](https://www.adafruit.com/product/4991)
  with a rotary encoder installed
- STEMMA QT cables to chain them

### I2C addresses (important)

STEMMA QT handles the wiring with no solder, but every device on the bus needs a
**unique I2C address**, which *does* require soldering the address jumpers. The
breakouts default to `0x36`; solder the `A0`/`A1`/`A2` pads (each adds 1/2/4 to
the base) so the four boards read `0x36`, `0x37`, `0x38`, `0x3A`. Adjust
`ENCODER_ADDRS[]` in [`src/main.cpp`](src/main.cpp) if you use different ones.

## Build & flash

Requires [PlatformIO](https://platformio.org/). To build and upload:

```bash
./flash.sh          # compile + upload (with checksum verify)
./flash.sh -c       # compile only
```

Uploads use `pio run -t upload` (bossac), which **checksum-verifies** the write.
If the board's 1200-baud auto-reset into the bootloader misbehaves, **double-tap
the RESET button** (the NeoPixel turns green and a `QTPY_BOOT` drive appears),
then run `./flash.sh` again.

`tools/bin2uf2.py` is a standalone helper that converts `firmware.bin` to a
drag-and-drop `.uf2`, if you prefer copying to the `QTPY_BOOT` drive.

## Test it

Open a gamepad tester such as <https://hardwaretester.com/gamepad>, press or
turn a knob to make the browser detect it, and confirm each encoder maps to its
own buttons.

## Tuning

Constants near the top of [`src/main.cpp`](src/main.cpp):

- `ENCODER_ADDRS[]` — the four I2C addresses
- `INVERT_DIRECTION[]` — flip CW/CCW per encoder
- `PULSE_MS` / `GAP_MS` — turn-click timing
- `BASE_COLOR[]`, `PRESS_COLOR`, `REST_LEVEL`, `FLASH_DECAY`, `BOOT_LEVEL` — LEDs
- `HOTPLUG_MS` — how often the bus is scanned for added/removed encoders

## License

[MIT](LICENSE) © 2026 Wright Bagwell
