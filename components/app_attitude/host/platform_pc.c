// SPDX-License-Identifier: Apache-2.0
/* PC adapter: drives the shared controller with a scripted flight so the
 * simulator exercises erection, banking, pitch, slip and the haptic alerts. */
#include <math.h>
#include <stdio.h>
#include "app_attitude.h"
#include "gsp_sim_bridge.h"

#define SAMPLE_PERIOD_MS    10
#define DEG_TO_RAD          0.01745329252f
#define RAD_TO_DEG          57.29577951f

typedef struct {
    float t;        /* seconds */
    float roll;     /* degrees, positive right */
    float pitch;    /* degrees, positive nose up */
    float slip;     /* lateral specific force, g */
} keyframe_t;

/* One 64-second loop; values are eased between keyframes. */
static const keyframe_t flight[] = {
    { 0.0f, 0.0f, 0.0f, 0.0f },
    { 6.0f, 0.0f, 0.0f, 0.0f },
    { 9.0f, 30.0f, 4.0f, 0.0f },
    { 16.0f, 30.0f, 4.0f, 0.0f },
    { 18.0f, 30.0f, 4.0f, 0.12f },
    { 21.0f, 0.0f, 0.0f, 0.0f },
    { 25.0f, 0.0f, 12.0f, 0.0f },
    { 30.0f, 0.0f, 12.0f, 0.0f },
    { 34.0f, -52.0f, 2.0f, 0.0f },
    { 40.0f, -52.0f, 2.0f, -0.08f },
    { 44.0f, 0.0f, -9.0f, 0.0f },
    { 50.0f, 0.0f, -9.0f, 0.0f },
    { 54.0f, 15.0f, 22.0f, 0.0f },
    { 58.0f, -15.0f, -20.0f, 0.0f },
    { 64.0f, 0.0f, 0.0f, 0.0f },
};

static struct {
    app_attitude_handle_t controller;
    void *timer;
    float time_s;
    float up[3];
    bool have_up;
} backend;

static float ease(float a, float b, float x)
{
    const float s = x * x * (3.0f - 2.0f * x);
    return a + (b - a) * s;
}

static keyframe_t sample_flight(float t)
{
    const size_t n = sizeof(flight) / sizeof(flight[0]);
    t = fmodf(t, flight[n - 1].t);
    for (size_t i = 0; i + 1 < n; ++i) {
        if (t <= flight[i + 1].t) {
            const float x = (t - flight[i].t) / (flight[i + 1].t - flight[i].t);
            return (keyframe_t) {
                t,
                ease(flight[i].roll, flight[i + 1].roll, x),
                ease(flight[i].pitch, flight[i + 1].pitch, x),
                ease(flight[i].slip, flight[i + 1].slip, x),
            };
        }
    }
    return flight[0];
}

static void attitude_up(float roll_deg, float pitch_deg, float up[3])
{
    const float r = roll_deg * DEG_TO_RAD;
    const float p = pitch_deg * DEG_TO_RAD;
    up[0] = -sinf(r) * cosf(p);
    up[1] = cosf(r) * cosf(p);
    up[2] = -sinf(p);   /* Nose (-z) up tips world-up toward -z. */
}

static void imu_tick(esp_gsp_handle_t ui, void *ctx)
{
    (void)ui;
    (void)ctx;
    const float dt = SAMPLE_PERIOD_MS / 1000.0f;
    backend.time_s += dt;
    const keyframe_t k = sample_flight(backend.time_s);
    float up[3];
    attitude_up(k.roll, k.pitch, up);
    if (!backend.have_up) {
        for (int i = 0; i < 3; ++i) {
            backend.up[i] = up[i];
        }
        backend.have_up = true;
    }
    /* Body rate that turns the previous up vector into the new one: w = du/dt x u. */
    const float du[3] = {
        (up[0] - backend.up[0]) / dt, (up[1] - backend.up[1]) / dt, (up[2] - backend.up[2]) / dt,
    };
    app_attitude_imu_sample_t s = {
        .gyro_dps = {
            (du[1] * up[2] - du[2] * up[1]) * RAD_TO_DEG,
            (du[2] * up[0] - du[0] * up[2]) * RAD_TO_DEG,
            (du[0] * up[1] - du[1] * up[0]) * RAD_TO_DEG,
        },
        .accel_g = { up[0] + k.slip, up[1], up[2] },
        .dt_s = dt,
    };
    for (int i = 0; i < 3; ++i) {
        backend.up[i] = up[i];
    }
    app_attitude_submit_imu(backend.controller, &s);
}

static void haptic(app_attitude_haptic_t pattern, void *ctx)
{
    (void)ctx;
    fprintf(stderr, "attitude_backend: haptic %s at t=%.1fs\n",
            pattern == APP_ATTITUDE_HAPTIC_BANK_WARNING ? "bank-warning"
            : (pattern == APP_ATTITUDE_HAPTIC_CLICK ? "click" : "level-set"),
            (double)backend.time_s);
}

esp_gsp_err_t gsp_bridge_app_init(esp_gsp_handle_t ui)
{
    const app_attitude_hooks_t hooks = { .haptic = haptic };
    esp_gsp_err_t err = app_attitude_create(ui, &hooks, &backend.controller);
    if (err != ESP_GSP_OK) {
        return err;
    }
    backend.timer = esp_gsp_timer_create(ui, SAMPLE_PERIOD_MS, imu_tick, NULL);
    if (!backend.timer) {
        (void)app_attitude_destroy(&backend.controller);
        return ESP_GSP_ERR_NO_MEM;
    }
    return ESP_GSP_OK;
}

void gsp_bridge_app_deinit(esp_gsp_handle_t ui)
{
    if (backend.timer) {
        (void)esp_gsp_timer_delete(ui, backend.timer);
        backend.timer = NULL;
    }
    app_attitude_snapshot_t snap;
    if (app_attitude_read(backend.controller, &snap) == ESP_GSP_OK) {
        fprintf(stderr,
                "attitude_backend: t=%.1fs roll=%.1f pitch=%.1f slip=%.2f erected=%d "
                "theme=%d style=%d worn=%d setup=%d frames=%u last_error=%d\n",
                (double)backend.time_s, (double)snap.roll_deg, (double)snap.pitch_deg,
                (double)snap.slip, snap.erected, (int)snap.theme, (int)snap.settings.style,
                snap.settings.worn, snap.setup_open, (unsigned)snap.frames,
                (int)snap.last_error);
    }
    const esp_gsp_err_t err = app_attitude_destroy(&backend.controller);
    if (err != ESP_GSP_OK) {
        fprintf(stderr, "attitude_backend: cleanup failed (%d)\n", err);
    }
}
