// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Private to app_attitude. Panel frame: x right, y up, z toward the viewer;
 * the aircraft nose points away from the viewer (-z), as on an instrument panel.
 * Units: rad/s, g and seconds. */
typedef struct {
    float gyro[3];
    float accel[3];
    float dt;
} attitude_filter_sample_t;

typedef struct {
    float roll_deg;     /* Positive in a right bank. */
    float pitch_deg;    /* Positive nose up. */
    float slip;         /* Ball position, -1 (full left) .. +1 (full right). */
    bool erected;       /* False while the gyro is still settling. */
} attitude_filter_output_t;

/* Gravity-vector observer with a slow, gated "erection" toward the measured
 * specific force, like the erection mechanism of a mechanical gyro horizon. */
typedef struct {
    float up[3];        /* Estimated world-up direction in the sensor panel frame. */
    float cal[3][3];    /* Level calibration applied at the output. */
    float ball_pos;     /* Ball angle along the tube, rad. */
    float ball_vel;
    float run_time;
    bool erected;
} attitude_filter_t;

/* Start un-erected; tumble offsets the initial estimate so it visibly settles. */
void attitude_filter_init(attitude_filter_t *filter, bool tumble);
void attitude_filter_update(attitude_filter_t *filter, const attitude_filter_sample_t *sample);
/* Treat the current estimate as level (roll = pitch = 0). */
void attitude_filter_level(attitude_filter_t *filter);
void attitude_filter_output(const attitude_filter_t *filter, attitude_filter_output_t *out);

#ifdef __cplusplus
}
#endif
