// SPDX-License-Identifier: Apache-2.0
#include "app_attitude.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>

#include "attitude_filter.h"
#include "attitude_render.h"
/* Canvas APIs take the raw bind ID; GSPC has no typed Canvas helper. */
#define GSP_BUNDLE_ENABLE_RAW_IDS 1
#include "bundle_gsp.h"

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "esp_timer.h"
#define PERF_LOG_PERIOD_US      5000000
static const char *TAG = "app_attitude";
#endif

#define FRAME_PERIOD_MS         16
#define BANK_WARN_DEG           45.0f
#define BANK_WARN_RESET_DEG     42.0f
#define REDRAW_ROLL_DEG         0.05f
#define REDRAW_PITCH_DEG        0.03f
#define REDRAW_SLIP             0.004f
#define DEG_TO_RAD              0.01745329252f

#define INPUT_ARG_TAP           0u
#define INPUT_ARG_LONG_PRESS    1u

/* Producer-side state (sensor task) and UI-side state (render task) are
 * separate; they share only the seqlock-published output and atomic flags. */
struct app_attitude {
    esp_gsp_handle_t ui;
    app_attitude_hooks_t hooks;

    /* Producer side. */
    attitude_filter_t filter;

    /* Published output. */
    atomic_uint seq;
    _Atomic float pub_roll;
    _Atomic float pub_pitch;
    _Atomic float pub_slip;
    atomic_bool pub_erected;
    atomic_bool level_request;
    atomic_bool level_done;

    /* UI side. */
    void *timer;
    attitude_view_t view;       /* What the canvas renders; touched only on the UI task. */
    bool need_full_repaint;
    bool pointer_down;
    int32_t press_x;            /* Where the current or last touch started. */
    int32_t press_y;
    bool bank_warned;
    uint32_t frames;
    esp_gsp_err_t last_error;
#ifdef ESP_PLATFORM
    /* Render-task-only performance counters, logged every few seconds. */
    int64_t perf_since_us;
    int64_t perf_draw_us;
    uint32_t perf_draw_calls;
    uint32_t perf_pixels;
    uint32_t perf_frames;
#endif
};

static void remember_error(struct app_attitude *state, esp_gsp_err_t err)
{
    if (err != ESP_GSP_OK) {
        state->last_error = err;
    }
}

static void read_published(struct app_attitude *state, attitude_filter_output_t *out)
{
    for (;;) {
        const unsigned s1 = atomic_load_explicit(&state->seq, memory_order_acquire);
        if (s1 & 1u) {
            continue;
        }
        out->roll_deg = atomic_load_explicit(&state->pub_roll, memory_order_relaxed);
        out->pitch_deg = atomic_load_explicit(&state->pub_pitch, memory_order_relaxed);
        out->slip = atomic_load_explicit(&state->pub_slip, memory_order_relaxed);
        out->erected = atomic_load_explicit(&state->pub_erected, memory_order_relaxed);
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&state->seq, memory_order_relaxed) == s1) {
            return;
        }
    }
}

static void publish(struct app_attitude *state, const attitude_filter_output_t *out)
{
    const unsigned s = atomic_load_explicit(&state->seq, memory_order_relaxed);
    atomic_store_explicit(&state->seq, s + 1u, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    atomic_store_explicit(&state->pub_roll, out->roll_deg, memory_order_relaxed);
    atomic_store_explicit(&state->pub_pitch, out->pitch_deg, memory_order_relaxed);
    atomic_store_explicit(&state->pub_slip, out->slip, memory_order_relaxed);
    atomic_store_explicit(&state->pub_erected, out->erected, memory_order_relaxed);
    atomic_store_explicit(&state->seq, s + 2u, memory_order_release);
}

static void haptic(struct app_attitude *state, app_attitude_haptic_t pattern)
{
    if (state->hooks.haptic) {
        state->hooks.haptic(pattern, state->hooks.ctx);
    }
}

static app_attitude_settings_t current_settings(const struct app_attitude *state)
{
    return (app_attitude_settings_t) {
        .style = (app_attitude_style_t)state->view.style,
        .night = state->view.night,
        .worn = state->view.worn,
    };
}

static void save_settings(struct app_attitude *state)
{
    if (state->hooks.save_settings) {
        const app_attitude_settings_t s = current_settings(state);
        state->hooks.save_settings(&s, state->hooks.ctx);
    }
}

static void prepare_layers(struct app_attitude *state)
{
    const uint32_t us = attitude_render_prepare(&state->view);
#ifdef ESP_PLATFORM
    ESP_LOGI(TAG, "style %d %s %s: layers built in %u ms", (int)state->view.style,
             state->view.night ? "night" : "day", state->view.worn ? "used" : "new",
             (unsigned)(us / 1000u));
#else
    (void)us;
#endif
}

static void draw_instrument(const esp_gsp_canvas_surface_t *surface, void *ctx)
{
#ifdef ESP_PLATFORM
    struct app_attitude *state = ctx;
    const int64_t start = esp_timer_get_time();
    attitude_render(&state->view, surface);
    state->perf_draw_us += esp_timer_get_time() - start;
    ++state->perf_draw_calls;
    state->perf_pixels += (uint32_t)surface->width * surface->height;
#else
    const struct app_attitude *state = ctx;
    attitude_render(&state->view, surface);
#endif
}

static void log_performance(struct app_attitude *state)
{
#ifdef ESP_PLATFORM
    const int64_t now = esp_timer_get_time();
    if (state->perf_since_us == 0) {
        state->perf_since_us = now;
        return;
    }
    const int64_t span = now - state->perf_since_us;
    if (span < PERF_LOG_PERIOD_US) {
        return;
    }
    const uint32_t frames = state->perf_frames ? state->perf_frames : 1u;
    uint32_t layer[ATTITUDE_RENDER_PROFILE_N];
    attitude_render_profile_take(layer);
    ESP_LOGD(TAG, "%.1f frames/s, draw %.1f ms/frame, %u kpx/frame, %u regions; "
             "base %.1f ladder %.1f marks %.1f overlay %.1f moving %.1f ms",
             (double)state->perf_frames * 1e6 / (double)span,
             (double)state->perf_draw_us / 1000.0 / frames,
             (unsigned)(state->perf_pixels / frames / 1000u),
             (unsigned)state->perf_draw_calls,
             layer[0] / 1000.0 / frames, layer[1] / 1000.0 / frames, layer[2] / 1000.0 / frames,
             layer[3] / 1000.0 / frames, layer[4] / 1000.0 / frames);
    state->perf_since_us = now;
    state->perf_draw_us = 0;
    state->perf_draw_calls = 0;
    state->perf_pixels = 0;
    state->perf_frames = 0;
#else
    (void)state;
#endif
}


static void frame_tick(esp_gsp_handle_t ui, void *ctx)
{
    struct app_attitude *state = ctx;
    attitude_filter_output_t out;
    read_published(state, &out);
    log_performance(state);

    const float bank = fabsf(out.roll_deg);
    if (!state->bank_warned && bank > BANK_WARN_DEG) {
        state->bank_warned = true;
        haptic(state, APP_ATTITUDE_HAPTIC_BANK_WARNING);
    } else if (state->bank_warned && bank < BANK_WARN_RESET_DEG) {
        state->bank_warned = false;
    }
    if (atomic_exchange(&state->level_done, false)) {
        haptic(state, APP_ATTITUDE_HAPTIC_LEVEL_SET);
    }

    attitude_view_t *v = &state->view;
    if (v->settings) {
        /* The placard is static: repaint only after an input changed it. */
        if (state->need_full_repaint) {
            remember_error(state, esp_gsp_canvas_invalidate(ui, GSP_ATTITUDE_BIND_INSTRUMENT));
            state->need_full_repaint = false;
            ++state->frames;
        }
        return;
    }
    const bool flag = !out.erected;
    const bool changed = fabsf(out.roll_deg - v->roll_deg) > REDRAW_ROLL_DEG ||
                         fabsf(out.pitch_deg - v->pitch_deg) > REDRAW_PITCH_DEG ||
                         fabsf(out.slip - v->slip) > REDRAW_SLIP || flag != v->gyro_flag;
    if (!changed && !state->need_full_repaint) {
        return;
    }
    v->roll_deg = out.roll_deg;
    v->pitch_deg = out.pitch_deg;
    v->slip = out.slip;
    v->gyro_flag = flag;
    esp_gsp_err_t err;
    if (state->need_full_repaint) {
        err = esp_gsp_canvas_invalidate(ui, GSP_ATTITUDE_BIND_INSTRUMENT);
    } else {
        /* Only the round face moves: repaint horizontal bands that hug it. */
        gsp_rect_t bands[ATTITUDE_RENDER_MAX_BANDS];
        const size_t count = attitude_render_dirty_bands(v, bands, ATTITUDE_RENDER_MAX_BANDS);
        err = ESP_GSP_OK;
        for (size_t i = 0; i < count && err == ESP_GSP_OK; ++i) {
            err = esp_gsp_canvas_invalidate_dirty(ui, GSP_ATTITUDE_BIND_INSTRUMENT, bands[i]);
        }
    }
    remember_error(state, err);
    if (err == ESP_GSP_OK) {
        state->need_full_repaint = false;
        ++state->frames;
#ifdef ESP_PLATFORM
        ++state->perf_frames;
#endif
    }
}

static void on_pointer(esp_gsp_handle_t ui, int32_t x, int32_t y, bool pressed, void *ctx)
{
    (void)ui;
    struct app_attitude *state = ctx;
    if (pressed && !state->pointer_down) {
        state->press_x = x;
        state->press_y = y;
    }
    state->pointer_down = pressed;
}

static void on_setup_tap(struct app_attitude *state, attitude_hit_t hit)
{
    attitude_view_t *v = &state->view;
    if (hit >= ATTITUDE_HIT_STYLE_FIRST && hit <= ATTITUDE_HIT_STYLE_LAST) {
        v->style = (attitude_style_t)(hit - ATTITUDE_HIT_STYLE_FIRST);
    } else if (hit == ATTITUDE_HIT_DAY_NIGHT) {
        v->night = !v->night;
    } else if (hit == ATTITUDE_HIT_WEAR) {
        v->worn = !v->worn;
    } else if (hit == ATTITUDE_HIT_LEVEL) {
        app_attitude_request_level(state);
        return;     /* The level haptic confirms it. */
    } else if (hit == ATTITUDE_HIT_EXIT) {
        v->settings = false;
        save_settings(state);
        prepare_layers(state);
    } else {
        return;
    }
    haptic(state, APP_ATTITUDE_HAPTIC_CLICK);
    state->need_full_repaint = true;
}

static void on_event(esp_gsp_handle_t ui, const esp_gsp_event_t *event, void *ctx)
{
    (void)ui;
    struct app_attitude *state = ctx;
    if (!gsp_attitude_event_is_face_input(event)) {
        return;
    }
    if (event->arg == INPUT_ARG_LONG_PRESS) {
        app_attitude_request_level(state);
        return;
    }
    if (event->arg != INPUT_ARG_TAP) {
        return;
    }
    attitude_view_t *v = &state->view;
    const attitude_hit_t hit = attitude_render_hit(v, (int)state->press_x, (int)state->press_y);
    if (v->settings) {
        on_setup_tap(state, hit);
    } else if (hit == ATTITUDE_HIT_MENU) {
        v->settings = true;
        haptic(state, APP_ATTITUDE_HAPTIC_CLICK);
        state->need_full_repaint = true;
    } else if (hit == ATTITUDE_HIT_FACE) {
        /* Tapping the face still switches day and night. */
        v->night = !v->night;
        save_settings(state);
        prepare_layers(state);
        state->need_full_repaint = true;
    }
}
esp_gsp_err_t app_attitude_create(esp_gsp_handle_t ui, const app_attitude_hooks_t *hooks,
                                  app_attitude_handle_t *out_handle)
{
    if (!out_handle) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    *out_handle = NULL;
    if (!ui) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    struct app_attitude *state = calloc(1, sizeof(*state));
    if (!state) {
        return ESP_GSP_ERR_NO_MEM;
    }
    state->ui = ui;
    if (hooks) {
        state->hooks = *hooks;
    }
    attitude_filter_init(&state->filter, true);
    attitude_filter_output_t initial;
    attitude_filter_output(&state->filter, &initial);
    publish(state, &initial);
    app_attitude_settings_t saved = {
        .style = APP_ATTITUDE_STYLE_VINTAGE,
        .night = false,
        .worn = true,
    };
    if (state->hooks.load_settings && state->hooks.load_settings(&saved, state->hooks.ctx)) {
        if ((unsigned)saved.style >= (unsigned)APP_ATTITUDE_STYLE_COUNT) {
            saved.style = APP_ATTITUDE_STYLE_VINTAGE;
        }
    }
    state->view = (attitude_view_t) {
        .roll_deg = initial.roll_deg,
        .pitch_deg = initial.pitch_deg,
        .gyro_flag = true,
        .style = (attitude_style_t)saved.style,
        .night = saved.night,
        .worn = saved.worn,
    };
    state->need_full_repaint = true;
    /* Build the cached layers before the canvas can draw (no render-task race). */
    prepare_layers(state);

    esp_gsp_err_t err = esp_gsp_canvas_set_draw_cb(ui, GSP_ATTITUDE_BIND_INSTRUMENT, draw_instrument, state);
    if (err == ESP_GSP_OK) {
        state->timer = esp_gsp_timer_create(ui, FRAME_PERIOD_MS, frame_tick, state);
        if (!state->timer) {
            err = ESP_GSP_ERR_NO_MEM;
        }
    }
    if (err == ESP_GSP_OK) {
        err = esp_gsp_on_event(ui, on_event, state);
    }
    if (err == ESP_GSP_OK) {
        err = esp_gsp_set_pointer_observer(ui, on_pointer, state);
    }
    if (err != ESP_GSP_OK) {
        (void)esp_gsp_set_pointer_observer(ui, NULL, NULL);
        (void)esp_gsp_on_event(ui, NULL, NULL);
        if (state->timer) {
            (void)esp_gsp_timer_delete(ui, state->timer);
        }
        (void)esp_gsp_canvas_stop(ui, GSP_ATTITUDE_BIND_INSTRUMENT);
        (void)esp_gsp_flush(ui, 250);
        free(state);
        return err;
    }
    *out_handle = state;
    return ESP_GSP_OK;
}

void app_attitude_submit_imu(app_attitude_handle_t handle, const app_attitude_imu_sample_t *sample)
{
    if (!handle || !sample) {
        return;
    }
    attitude_filter_sample_t s = { .dt = sample->dt_s };
    for (int i = 0; i < 3; ++i) {
        s.gyro[i] = sample->gyro_dps[i] * DEG_TO_RAD;
        s.accel[i] = sample->accel_g[i];
    }
    attitude_filter_update(&handle->filter, &s);
    if (atomic_exchange(&handle->level_request, false)) {
        attitude_filter_level(&handle->filter);
        atomic_store(&handle->level_done, true);
    }
    attitude_filter_output_t out;
    attitude_filter_output(&handle->filter, &out);
    publish(handle, &out);
}

void app_attitude_request_level(app_attitude_handle_t handle)
{
    if (handle) {
        atomic_store(&handle->level_request, true);
    }
}

esp_gsp_err_t app_attitude_read(app_attitude_handle_t handle, app_attitude_snapshot_t *out)
{
    if (!handle || !out) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    attitude_filter_output_t pub;
    read_published(handle, &pub);
    *out = (app_attitude_snapshot_t) {
        .roll_deg = pub.roll_deg,
        .pitch_deg = pub.pitch_deg,
        .slip = pub.slip,
        .erected = pub.erected,
        .theme = handle->view.night ? APP_ATTITUDE_THEME_NIGHT : APP_ATTITUDE_THEME_STANDARD,
        .settings = current_settings(handle),
        .setup_open = handle->view.settings,
        .frames = handle->frames,
        .last_error = handle->last_error,
    };
    return ESP_GSP_OK;
}

esp_gsp_err_t app_attitude_destroy(app_attitude_handle_t *handle)
{
    if (!handle) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    struct app_attitude *state = *handle;
    if (!state) {
        return ESP_GSP_OK;
    }
    esp_gsp_err_t err = esp_gsp_set_pointer_observer(state->ui, NULL, NULL);
    if (err == ESP_GSP_OK) {
        err = esp_gsp_on_event(state->ui, NULL, NULL);
    }
    if (err == ESP_GSP_OK && state->timer) {
        err = esp_gsp_timer_delete(state->ui, state->timer);
        if (err == ESP_GSP_OK) {
            state->timer = NULL;
        }
    }
    if (err == ESP_GSP_OK) {
        err = esp_gsp_canvas_stop(state->ui, GSP_ATTITUDE_BIND_INSTRUMENT);
    }
    if (err != ESP_GSP_OK) {
        return err;
    }
    /* The draw callback may still hold ctx until the stop has rendered. */
    (void)esp_gsp_flush(state->ui, 250);
    free(state);
    *handle = NULL;
    return ESP_GSP_OK;
}
