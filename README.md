# Attitude Indicator for ESP-Mosaico

An aircraft attitude indicator (artificial horizon) for the
[ESP-Mosaico](https://mosaico.ai) board. It fuses the onboard BMI270 gyroscope
and accelerometer and draws a realistic instrument on the 480×480 display in
six instrument styles, each with day and night lighting and, for the analog
ones, a new or a used finish.

![Cover](release/images/cover.jpg)

| Vintage | Cold War | Soviet |
| --- | --- | --- |
| ![](release/images/vintage_day.png) | ![](release/images/coldwar_day.png) | ![](release/images/soviet_day.png) |
| **Modern** | **Glass** | **HUD** |
| ![](release/images/modern_day.png) | ![](release/images/glass_day.png) | ![](release/images/hud_night.png) |

> For entertainment, education and demonstration only. Not for navigation or
> any real flight use.

## Styles

| Style | Inspired by | Night lighting |
| --- | --- | --- |
| **VINTAGE** | 1940s black bakelite instruments, CLIMB/DIVE card, knurled bezel, slotted screws | Green radium glow |
| **COLD WAR** | Military jet attitude spheres: square case on a grey panel, glide-slope dots, striped OFF flag, PULL TO CAGE knob | Red flood lighting |
| **SOVIET** | Soviet cockpits: turquoise panel, Cyrillic markings (КРЕН, КАБР., ПИК.). Soviet convention: the horizon only pitches and the aircraft silhouette banks | Green luminous paint |
| **MODERN** | Western standby instruments: clean, orange aircraft on a stand | Dimmed |
| **GLASS** | EFIS primary flight display with digital roll and pitch readouts | Dark mode |
| **HUD** | Head-up display symbology with a flight-path marker | Dim green |

The analog styles have a NEW or USED finish: worn paint at the edges with bare
metal, mottling, scratches, and dust on the cover glass.

## Features

- Sky/ground card with a pitch ladder; each style has its own ladder.
- Bank scale with early-warning triangles at 45° (style dependent).
- Inclinometer (slip/skid ball) with damped, liquid-like motion.
- Warning flag at power-up until the horizon has erected, like a real
  vacuum gyro.
- Vibration pulse when the bank passes 45°.
- INSTRUMENT SETUP placard opened with the knob in the bottom right corner;
  the choice of style, lighting and finish is remembered across restarts.
- Level calibration: hold the AI button (or long-press the screen) in any
  mounting position.

## Using it

Hold the board upright with the screen facing you, like an instrument in a
panel. The aircraft nose points away from you: tilting the top edge toward you
is nose up (sky), away from you is nose down (ground). Rotating the board in the
screen plane banks the aircraft.

| Input | Action |
| --- | --- |
| Tap the knob in the bottom right corner (MENU on GLASS and HUD) | Open INSTRUMENT SETUP: style, DAY/NIGHT, NEW/USED, SET LEVEL; PUSH TO EXIT closes it |
| Tap anywhere else on the instrument | Switch day / night |
| Hold the AI button, or long-press the screen | Set the current attitude as level (double vibration) |

## Install a release

Clone this repository into the `projects/` folder of an
[esp-mosaico-vibe](https://github.com/esp-mosaico/esp-mosaico-vibe) workspace
(see "Build from source" below) and run the install **from the project folder**,
with the board connected:

```sh
cd projects/attitude
python ../../mosaico.py iris system-update --bundle release/attitude-2.0.0.irisfw
```

With `--bundle`, `mosaico.py` takes the project from the current folder and does
not accept `--project`, so the same command fails from the workspace root when
the workspace holds more than one project.

Requires ESP-Mosaico (ESP32-S31) with Vibe Mode 0.2 or later.

## Build from source

This project lives in the `projects/` folder of an
[esp-mosaico-vibe](https://github.com/esp-mosaico/esp-mosaico-vibe) workspace
(it references the workspace's pinned submodules through relative paths).

```sh
git clone https://github.com/esp-mosaico/esp-mosaico-vibe
cd esp-mosaico-vibe
git submodule update --init submodule/esp-mosaico-utils submodule/esp-mosaico-bsp
git clone https://github.com/KalinVarbanov/mosaico-attitude-indicator projects/attitude
# Activate ESP-IDF at commit 7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe (target esp32s31)
idf.py -C projects/attitude -D IDF_TARGET=esp32s31 reconfigure
python mosaico.py project sim --project projects/attitude --interactive   # PC simulator
python mosaico.py iris system-update --project projects/attitude          # install on the board
```

On Windows the simulator needs a host C compiler (MSYS2 MinGW64 gcc) and
`CMAKE_GENERATOR=Ninja`, `CC=gcc` in the environment.

## Project layout

| Path | Purpose |
| --- | --- |
| `components/app_attitude/` | Portable instrument: sensor fusion, renderer, styles, setup placard, controller; shared by device and simulator ([details](components/app_attitude/README.md)) |
| `components/app_attitude/host/` | PC simulator adapter with a scripted flight profile |
| `components/app_motion/` | Device adapter: BMI270 sampling, gyro bias calibration, AI button, vibration motor |
| `components/app_display/` | BSP display and touch setup for GSP |
| `components/app_config/` | Read-only access to Vibe Mode shared settings |
| `main/` | Device composition root |
| `tools/render_shots/` | Renders store screenshots, cover and icon with the device renderer |
| `release/` | Released firmware bundle and images |

## How it works

- **Sensor fusion:** a gravity-vector observer integrates the gyro (200 Hz) and
  slowly erects toward the accelerometer only near 1 g, so the horizon behaves
  like a mechanical gyro with an erection mechanism.
- **Rendering:** the whole instrument is drawn into one GSP Canvas with
  anti-aliased primitives and a vector stencil font. Everything static,
  including the procedural wear, is baked once per style into PSRAM; each frame
  draws only the card (fixed-point run fills), the ladder and the moving parts
  inside the face.

## License

Apache License 2.0. See [LICENSE](LICENSE).
