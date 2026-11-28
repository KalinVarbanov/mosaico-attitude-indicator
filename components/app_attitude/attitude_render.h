// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_gsp.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Private to app_attitude: draws the instrument into a GSP Canvas region. */
#define ATTITUDE_SCREEN_SIZE 480

typedef enum {
    ATTITUDE_THEME_STANDARD = 0,
    ATTITUDE_THEME_NIGHT,
    ATTITUDE_THEME_COUNT,
} attitude_theme_t;

typedef struct {
    float roll_deg;
    float pitch_deg;
    float slip;          /* -1 .. +1 */
    bool gyro_flag;      /* Red GYRO warning flag visible. */
    attitude_theme_t theme;
} attitude_view_t;

/* Horizontal bands (4-pixel aligned in x) covering every pixel that changes
 * when only the attitude, slip or flag moves. Returns the band count. */
#define ATTITUDE_RENDER_MAX_BANDS 8
size_t attitude_render_dirty_bands(gsp_rect_t *out, size_t max);

/* Accumulated render time per layer (base, ladder, bank, slip, aircraft); reset on read. */
#define ATTITUDE_RENDER_PROFILE_N 5
void attitude_render_profile_take(uint32_t out_us[ATTITUDE_RENDER_PROFILE_N]);

/* Fill every pixel of surface (canvas == screen coordinates). */
void attitude_render(const attitude_view_t *view, const esp_gsp_canvas_surface_t *surface);

#ifdef __cplusplus
}
#endif
