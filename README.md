# Attitude Indicator for ESP-Mosaico

A classic aircraft attitude indicator (artificial horizon) for the
[ESP-Mosaico](https://mosaico.ai) board. It fuses the onboard BMI270 gyroscope
and accelerometer, draws a realistic instrument on the 480×480 display and
offers a Standard (day) and a Night theme.

![Cover](release/images/cover.jpg)

| Standard | Startup (GYRO flag) | Night | Night, steep bank |
| --- | --- | --- | --- |
| ![](release/images/standard_right_turn.png) | ![](release/images/standard_startup.png) | ![](release/images/night_left_climb.png) | ![](release/images/night_steep_bank.png) |

> For entertainment, education and demonstration only. Not for navigation or
> any real flight use.

## Features

- Sky/ground card with a pitch ladder from −90° to +90°; lines widen with angle.
- Bank scale with 10°, 20°, 30° and 60° marks and early-warning triangles at 45°.
- Inclinometer (slip/skid ball) with damped, liquid-like motion.
- Red **GYRO** flag at power-up until the horizon has erected, like a real
  vacuum gyro.
- Vibration pulse when the bank passes 45°.
- Standard and Night themes; tap the screen to switch.
- Level calibration: hold the AI button (or long-press the screen) in any
  mounting position.

## Using it

Hold the board upright with the screen facing you, like an instrument in a
panel. The aircraft nose points away from you: tilting the top edge toward you
is nose up (sky), away from you is nose down (ground). Rotating the board in the
screen plane banks the aircraft.

| Input | Action |
| --- | --- |
| Tap the screen | Switch Standard / Night theme |
| Hold the AI button, or long-press the screen | Set the current attitude as level (double vibration) |

## Install a release

Download `release/attitude-1.0.0.irisfw` and install it from an
[esp-mosaico-vibe](https://github.com/esp-mosaico/esp-mosaico-vibe) workspace:

```sh
python mosaico.py iris system-update --bundle path/to/attitude-1.0.0.irisfw
```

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
| `components/app_attitude/` | Portable instrument: sensor fusion, renderer, controller; shared by device and simulator ([details](components/app_attitude/README.md)) |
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
  anti-aliased primitives and a vector stencil font. Static parts are cached per
  theme, the card uses fixed-point run fills and only the round face is
  repainted, at about 12 ms per frame on the device.

## License

Apache License 2.0. See [LICENSE](LICENSE).
