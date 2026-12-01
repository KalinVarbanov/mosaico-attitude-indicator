# IDEA Center listing: Attitude Indicator 2.0

Copy each field into the "Software" publishing form on mosaico.ai.

## Title

Attitude Indicator

## Summary (500 characters max)

An aircraft attitude indicator (artificial horizon) for ESP-Mosaico in six real instrument styles: Vintage, Cold War, Soviet, Modern, Glass (EFIS) and HUD, each with day and night lighting and a new or used finish. It fuses the BMI270 gyroscope and accelerometer, with slip ball, warning flag at start-up and a vibration at 45° bank. Pick the style on the INSTRUMENT SETUP placard behind the knob; your choice is remembered.

## Software Category

Choose the closest match in the drop-down, for example "Tools", "Sensors" or
"Education", depending on what the site offers.

## GitHub Link

https://github.com/KalinVarbanov/mosaico-attitude-indicator

## Images (first image is the cover)

1. `images/cover.jpg` (1920×1080, cover)
2. `images/vintage_day.png`
3. `images/coldwar_day.png`
4. `images/soviet_night.png`
5. `images/modern_day.png`
6. `images/glass_day.png`
7. `images/hud_night.png`
8. `images/settings_coldwar.png`
9. `images/vintage_night.png`

Also available: `coldwar_night.png`, `coldwar_new_flag.png`, `soviet_day.png`,
`modern_night.png`, `glass_night.png`, `hud_day.png`, `settings_vintage_night.png`,
`icon_64.png`.

## Software Files

`attitude-2.0.0.irisfw` (Vibe Mode 0.2 System Update bundle, 887,864 bytes,
SHA-256 `3fd52b9c784093d75632c822aea68e04e3799be965299a576b476d57e78c3f1d`)

## Content (Markdown)

```markdown
## Attitude Indicator

An aircraft attitude indicator (artificial horizon) for the ESP-Mosaico board, built to look and behave like real panel instruments, in six styles inspired by real cockpits.

> For entertainment, education and demonstration only. Not for navigation or any real flight use.

### Six instrument styles

- **Vintage:** 1940s black bakelite instrument with CLIMB/DIVE card, knurled bezel and slotted screws. Green radium glow at night.
- **Cold War:** military jet attitude sphere in a square case on a grey panel, glide-slope dots, striped OFF flag and PULL TO CAGE knob. Red flood lighting at night.
- **Soviet:** turquoise panel and Cyrillic markings (КРЕН, КАБР., ПИК.), following the Soviet convention: the horizon only moves in pitch and the aircraft silhouette banks. Green luminous paint at night.
- **Modern:** clean Western standby instrument with an orange aircraft on a stand.
- **Glass:** EFIS primary flight display with digital roll and pitch readouts and a dark night mode.
- **HUD:** head-up display symbology with a flight-path marker.

Every style has day and night lighting. The analog styles also have a **new** or **used** finish: worn paint at the edges with bare metal, mottling, scratches and dust on the cover glass.

### Features

- Sky/ground card with a style-specific pitch ladder and bank scale.
- **Slip/skid ball** with damped, liquid-like motion.
- **Warning flag** at power-up until the horizon has erected, like a real vacuum gyro.
- **Haptic warning:** a vibration pulse when the bank passes 45°.
- **INSTRUMENT SETUP placard** behind the knob in the bottom right corner: style tiles, DAY/NIGHT and NEW/USED toggle switches, SET LEVEL. Your choice is remembered across restarts.
- Smooth: static parts and wear are pre-rendered once, so each frame takes about 10–12 ms to draw on the device.

### Sensors used

- **BMI270 gyroscope and accelerometer** at 200 Hz, with automatic gyro bias calibration at start-up.
- A gravity-vector observer integrates the gyro and slowly erects toward the accelerometer only near 1 g, so the horizon behaves like a mechanical gyro with an erection mechanism.
- Vibration motor for the bank warning, control clicks and level confirmation.

### How to use

1. Hold the board upright with the screen facing you, like an instrument in a panel. The aircraft nose points away from you.
2. Hold the **AI button** (or long-press the screen) to set the current attitude as level. A double vibration confirms it.
3. Tap the **knob in the bottom right corner** (MENU on Glass and HUD) to open INSTRUMENT SETUP. Choose a style, lighting and finish, then tap **PUSH TO EXIT**.
4. Tap anywhere else on the instrument to switch between day and night.

### Compatibility

- ESP-Mosaico (ESP32-S31), Vibe Mode 0.2 or later.
- Built with ESP-IDF commit 7b9cc1ac and ESP-GSP 1.5.1.

### Source code

Full source, simulator support and build instructions are on GitHub (link above). Licensed under Apache 2.0.
```
