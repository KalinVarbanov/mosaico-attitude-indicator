# app_attitude

Portable attitude indicator (artificial horizon) shared by the device and the
GSP simulator.

| File | Role |
| --- | --- |
| `attitude_filter.c` | Gravity-vector observer: gyro integration with slow, gated erection toward the accelerometer; level calibration; damped inclinometer ball |
| `attitude_render.c` | Draws the whole 480x480 instrument into a GSP Canvas: case, bezel, sky/ground card, widening pitch ladder, bank scale with 45° warning triangles, slip tube, GYRO flag, miniature aircraft. Stencil vector font, anti-aliased primitives |
| `app_attitude.c` | Controller: publishes filter output (seqlock), repaints at up to 30 Hz only when something moved, handles touch, raises haptic events |
| `ui/main.json` | One full-screen Canvas placeholder with tap / long-press callbacks |
| `host/` | PC adapter that flies a scripted 64-second profile |

## Frames and conventions

Samples use the panel frame: x right, y up, z toward the viewer, gyro in °/s and
accelerometer in g. Roll is positive in a right bank, pitch positive nose up.
The device adapter (`components/app_motion`) maps BMI270 axes to this frame.

## Interaction

| Input | Result |
| --- | --- |
| Tap the screen | Switch between the Standard and Night themes |
| Long-press the screen, or hold the AI button | Take the current attitude as level (double vibration) |
| Bank beyond 45° | One vibration pulse; re-arms below 42° |
| Power-up | Red GYRO flag until the horizon has erected (about 2–3 s) |

## Threading

`app_attitude_submit_imu()` runs the filter on the caller's task (single
producer). The UI task reads a seqlock-published snapshot from a 33 ms GSP
timer; the Canvas draw callback and the timer both run on the render task.
`app_attitude_request_level()` is safe from any task. Hooks run on the render
task and must not block.

## Simulator

```sh
python mosaico.py project sim --project projects/attitude --interactive
```

On Windows set `CMAKE_GENERATOR=Ninja` and `CC=gcc` (MSYS2 MinGW64) first.
The placeholder PNG is regenerated with `python ui/make_placeholder.py`.
