// SPDX-License-Identifier: Apache-2.0
#include "attitude_filter.h"

#include <math.h>
#include <string.h>

#define RAD_TO_DEG 57.29577951f
#define DEG_TO_RAD 0.01745329252f

/* Erection: proportional pull toward the accelerometer, only near 1 g. */
#define ERECT_GAIN_PER_S        0.8f
#define ACCEL_GATE_LOW_G        0.80f
#define ACCEL_GATE_HIGH_G       1.20f
#define ERECTED_ERROR_DEG       2.5f
#define MIN_SPIN_UP_S           1.5f
#define MAX_DT_S                0.1f

/* Initial tumble so the flag and erection are visible at power-up. */
#define TUMBLE_ROLL_DEG         24.0f
#define TUMBLE_PITCH_DEG        -11.0f

/* Ball in a damped liquid tube: stiffness, damping and travel. */
#define BALL_STIFFNESS          40.0f
#define BALL_DAMPING            9.0f
#define BALL_TRAVEL_RAD         0.35f

static void normalize3(float v[3])
{
    const float n = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (n > 1e-6f) {
        v[0] /= n;
        v[1] /= n;
        v[2] /= n;
    }
}

static void mat_vec(const float m[3][3], const float v[3], float out[3])
{
    for (int i = 0; i < 3; ++i) {
        out[i] = m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2];
    }
}

static void set_identity(float m[3][3])
{
    memset(m, 0, sizeof(float) * 9);
    m[0][0] = m[1][1] = m[2][2] = 1.0f;
}

void attitude_filter_init(attitude_filter_t *filter, bool tumble)
{
    memset(filter, 0, sizeof(*filter));
    set_identity(filter->cal);
    float roll = 0.0f;
    float pitch = 0.0f;
    if (tumble) {
        roll = TUMBLE_ROLL_DEG * DEG_TO_RAD;
        pitch = TUMBLE_PITCH_DEG * DEG_TO_RAD;
    }
    filter->up[0] = -sinf(roll) * cosf(pitch);
    filter->up[1] = cosf(roll) * cosf(pitch);
    filter->up[2] = -sinf(pitch);
}

void attitude_filter_update(attitude_filter_t *filter, const attitude_filter_sample_t *sample)
{
    float dt = sample->dt;
    if (!(dt > 0.0f)) {
        return;
    }
    if (dt > MAX_DT_S) {
        dt = MAX_DT_S;
    }
    filter->run_time += dt;

    /* A world-fixed vector seen from a rotating body: du/dt = u x w. */
    float *u = filter->up;
    const float *w = sample->gyro;
    const float du[3] = {
        u[1] * w[2] - u[2] * w[1],
        u[2] * w[0] - u[0] * w[2],
        u[0] * w[1] - u[1] * w[0],
    };
    for (int i = 0; i < 3; ++i) {
        u[i] += du[i] * dt;
    }
    normalize3(u);

    const float *a = sample->accel;
    const float a_norm = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    if (a_norm > ACCEL_GATE_LOW_G && a_norm < ACCEL_GATE_HIGH_G) {
        const float measured[3] = { a[0] / a_norm, a[1] / a_norm, a[2] / a_norm };
        const float k = ERECT_GAIN_PER_S * dt;
        for (int i = 0; i < 3; ++i) {
            u[i] += k * (measured[i] - u[i]);
        }
        normalize3(u);
        float dot = u[0] * measured[0] + u[1] * measured[1] + u[2] * measured[2];
        dot = fminf(1.0f, fmaxf(-1.0f, dot));
        if (!filter->erected && filter->run_time >= MIN_SPIN_UP_S &&
                acosf(dot) * RAD_TO_DEG < ERECTED_ERROR_DEG) {
            filter->erected = true;
        }
    }

    /* Inclinometer ball: settles toward the panel-frame lateral force. */
    float ap[3];
    mat_vec(filter->cal, a, ap);
    float target = 0.0f;
    if (a_norm > 0.2f) {
        target = atan2f(-ap[0], fmaxf(0.05f, ap[1]));
    }
    target = fminf(BALL_TRAVEL_RAD, fmaxf(-BALL_TRAVEL_RAD, target));
    const float accel_ball = -BALL_STIFFNESS * (filter->ball_pos - target) -
                             BALL_DAMPING * filter->ball_vel;
    filter->ball_vel += accel_ball * dt;
    filter->ball_pos += filter->ball_vel * dt;
    if (fabsf(filter->ball_pos) > BALL_TRAVEL_RAD) {
        filter->ball_pos = copysignf(BALL_TRAVEL_RAD, filter->ball_pos);
        filter->ball_vel = 0.0f;
    }
}

void attitude_filter_level(attitude_filter_t *filter)
{
    /* Minimal rotation taking the current up estimate onto panel +y. */
    const float *u = filter->up;
    const float v[3] = { -u[2], 0.0f, u[0] };   /* u x (0, 1, 0) */
    const float c = u[1];
    if (c < -0.999f) {
        set_identity(filter->cal);
        filter->cal[0][0] = -1.0f;
        filter->cal[1][1] = -1.0f;
        return;
    }
    const float k[3][3] = {
        { 0.0f, -v[2], v[1] },
        { v[2], 0.0f, -v[0] },
        { -v[1], v[0], 0.0f },
    };
    const float scale = 1.0f / (1.0f + c);
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            float k2 = 0.0f;
            for (int n = 0; n < 3; ++n) {
                k2 += k[i][n] * k[n][j];
            }
            filter->cal[i][j] = (i == j ? 1.0f : 0.0f) + k[i][j] + k2 * scale;
        }
    }
}

void attitude_filter_output(const attitude_filter_t *filter, attitude_filter_output_t *out)
{
    float up[3];
    mat_vec(filter->cal, filter->up, up);
    out->roll_deg = atan2f(-up[0], up[1]) * RAD_TO_DEG;
    /* The nose points away from the viewer (-z): nose up tips world-up toward -z. */
    out->pitch_deg = atan2f(-up[2], sqrtf(up[0] * up[0] + up[1] * up[1])) * RAD_TO_DEG;
    out->slip = filter->ball_pos / BALL_TRAVEL_RAD;
    out->erected = filter->erected;
}
