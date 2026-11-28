# IDEA Center listing: Attitude Indicator

Copy each field into the "Software" publishing form on mosaico.ai.

## Title

Attitude Indicator

## Summary (500 characters max)

A classic aircraft attitude indicator (artificial horizon) for ESP-Mosaico. It fuses the BMI270 gyroscope and accelerometer and draws a realistic instrument: sky/ground card, widening pitch ladder, bank scale with 45° warning triangles, slip ball and a GYRO flag at start-up. Two themes, Standard and Night (tap to switch). Hold the AI button to set level in any position. The board vibrates when the bank passes 45°.

## Software Category

Choose the closest match in the drop-down, for example "Tools", "Sensors" or
"Education", depending on what the site offers.

## GitHub Link

https://github.com/KalinVarbanov/mosaico-attitude-indicator

## Images (first image is the cover)

1. `images/cover.jpg` (1920×1080, cover)
2. `images/standard_right_turn.png`
3. `images/night_left_climb.png`
4. `images/standard_startup.png`
5. `images/night_steep_bank.png`
6. `images/standard_level.png`
7. `images/night_level.png`

## Software Files

`attitude-1.0.0.irisfw` (Vibe Mode 0.2 System Update bundle, 864,318 bytes,
SHA-256 `3c81cb5b17f09b360cbb1570bc4a20e240808a0882ae018e7200625d2c4a248c`)

## Content (Markdown)

```markdown
## Attitude Indicator

A classic aircraft attitude indicator (artificial horizon) for the ESP-Mosaico board, built to look and behave like a real panel instrument.

> For entertainment, education and demonstration only. Not for navigation or any real flight use.

### Features

- **Realistic instrument face:** sky/ground card, pitch ladder from -90° to +90° whose lines widen with angle, fixed miniature aircraft and four panel screws.
- **Bank scale** with 10°, 20°, 30° and 60° marks and early-warning triangles at 45°.
- **Slip/skid ball** with damped, liquid-like motion.
- **GYRO flag:** a red warning flag at power-up until the horizon has erected, like a real vacuum gyro.
- **Haptic warning:** a vibration pulse when the bank passes 45°.
- **Two themes:** Standard (classic blue and brown) and Night (orange and cream on black, easy on the eyes and on the AMOLED battery).

### Sensors used

- **BMI270 gyroscope and accelerometer** at 200 Hz, with automatic gyro bias calibration at start-up.
- A gravity-vector observer integrates the gyro and slowly erects toward the accelerometer only near 1 g, so the horizon behaves like a mechanical gyro with an erection mechanism.
- Vibration motor for the bank warning and for confirming level calibration.

### How to use

1. Hold the board upright with the screen facing you, like an instrument in a panel. The aircraft nose points away from you.
2. Hold the **AI button** (or long-press the screen) to set the current attitude as level. A double vibration confirms it.
3. Tilt the top edge toward you for nose up (sky), away from you for nose down (ground). Rotate the board in the screen plane to bank.
4. **Tap the screen** to switch between the Standard and Night themes.

### Compatibility

- ESP-Mosaico (ESP32-S31), Vibe Mode 0.2 or later.
- Built with ESP-IDF commit 7b9cc1ac and ESP-GSP 1.5.1.

### Source code

Full source, simulator support and build instructions are on GitHub (link above). Licensed under Apache 2.0.
```
