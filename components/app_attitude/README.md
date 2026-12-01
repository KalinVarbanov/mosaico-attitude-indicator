# app_attitude

Portable attitude indicator (artificial horizon) shared by the device and the
GSP simulator.

| File | Role |
| --- | --- |
| `attitude_filter.c` | Gravity-vector observer: gyro integration with slow, gated erection toward the accelerometer; level calibration; damped inclinometer ball |
| `attitude_render.c` | Draws the 480x480 instrument into a GSP Canvas for six styles: cached background (panel, case, bezel, hardware, wear) and overlay (marks, rim shading, cover glass, glow), fixed-point sky/ground card, style-specific pitch ladders and moving parts |
| `attitude_style.c` | Style table: geometry choices, fonts and day/night palettes of VINTAGE, COLD WAR, SOVIET, MODERN, GLASS and HUD |
| `attitude_settings.c` | INSTRUMENT SETUP placard and its touch targets |
| `attitude_draw.c` | Anti-aliased primitives, stencil vector font (Latin, digits, Soviet Cyrillic capitals), rotated text sprites, value noise |
| `app_attitude.c` | Controller: publishes filter output (seqlock), repaints only when something moved, handles touch and settings, raises haptic events |
| `ui/main.json` | One full-screen Canvas placeholder with tap / long-press callbacks |
| `host/` | PC adapter that flies a scripted 64-second profile |

## Frames and conventions

Samples use the panel frame: x right, y up, z toward the viewer, gyro in °/s and
accelerometer in g. Roll is positive in a right bank, pitch positive nose up.
The device adapter (`components/app_motion`) maps BMI270 axes to this frame.

SOVIET follows the Soviet instrument convention: the horizon only moves in
pitch and the aircraft silhouette banks against a fixed bank scale. All other
styles use the Western convention (the horizon banks, the aircraft is fixed).

## Interaction

| Input | Result |
| --- | --- |
| Tap the setup knob (bottom right; MENU on GLASS and HUD) | Open INSTRUMENT SETUP |
| Tap anywhere else on the instrument | Switch day and night |
| On the placard | Tap a style tile, the DAY/NIGHT or NEW/USED switch, SET LEVEL, or the PUSH TO EXIT knob |
| Long-press the screen, or hold the AI button | Take the current attitude as level (double vibration) |
| Bank beyond 45° | One vibration pulse; re-arms below 42° |
| Power-up | Warning flag until the horizon has erected (about 2–3 s) |

Taps use the press position from the GSP pointer observer. Settings are loaded
and saved through the optional `load_settings` / `save_settings` hooks; the
device stores them in its own NVS namespace.

## Performance

Static parts never cost frame time. When the style, lighting or finish
changes, the renderer bakes a full-screen RGB565 background (including the
procedural wear: mottling, grime, edge chips with bare metal, scratches,
specks) and a colour+coverage overlay (marks, rim shading, cover-glass
reflection and dust, night glow) once into PSRAM. Each frame then draws only
the card (fixed-point runs), the ladder, the overlay composite and the moving
parts inside the dirty bands.

## Threading

`app_attitude_submit_imu()` runs the filter on the caller's task (single
producer). The UI task reads a seqlock-published snapshot from a 16 ms GSP
timer; the Canvas draw callback, the timer, events and the pointer observer all
run on the render task. `app_attitude_request_level()` is safe from any task.
Hooks run on the render task; `haptic` must not block.

## Simulator

```sh
python mosaico.py project sim --project projects/attitude --interactive
```

On Windows set `CMAKE_GENERATOR=Ninja` and `CC=gcc` (MSYS2 MinGW64) first.
The placeholder PNG is regenerated with `python ui/make_placeholder.py`.
