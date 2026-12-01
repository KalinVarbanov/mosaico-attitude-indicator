// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_gsp.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Private to app_attitude: draws the instrument into a GSP Canvas region. */
#define ATTITUDE_SCREEN_SIZE 480

typedef enum {
    ATTITUDE_STYLE_VINTAGE = 0,     /* 1940s black bakelite, radium paint. */
    ATTITUDE_STYLE_COLD_WAR,        /* Military jet sphere, grey panel. */
    ATTITUDE_STYLE_SOVIET,          /* Turquoise panel, moving aircraft symbol. */
    ATTITUDE_STYLE_MODERN,          /* Western standby instrument. */
    ATTITUDE_STYLE_GLASS,           /* EFIS primary flight display. */
    ATTITUDE_STYLE_HUD,             /* Head-up display symbology. */
    ATTITUDE_STYLE_COUNT,
} attitude_style_t;

typedef struct {
    float roll_deg;
    float pitch_deg;
    float slip;          /* -1 .. +1 */
    bool gyro_flag;      /* Warning flag visible (style specific). */
    attitude_style_t style;
    bool night;
    bool worn;           /* Used look (analog styles only). */
    bool settings;       /* Show the setup placard instead of the instrument. */
} attitude_view_t;

/* Touch targets in screen pixels. */
typedef enum {
    ATTITUDE_HIT_NONE = 0,
    ATTITUDE_HIT_FACE,              /* Instrument: anywhere but the setup control. */
    ATTITUDE_HIT_MENU,              /* Instrument: the setup knob or button. */
    ATTITUDE_HIT_STYLE_FIRST,       /* Setup: style tiles, STYLE_FIRST + style. */
    ATTITUDE_HIT_STYLE_LAST = ATTITUDE_HIT_STYLE_FIRST + ATTITUDE_STYLE_COUNT - 1,
    ATTITUDE_HIT_DAY_NIGHT,
    ATTITUDE_HIT_WEAR,
    ATTITUDE_HIT_LEVEL,
    ATTITUDE_HIT_EXIT,
} attitude_hit_t;

attitude_hit_t attitude_render_hit(const attitude_view_t *view, int x, int y);

/* True when the style has a NEW / USED finish. */
bool attitude_style_wearable(attitude_style_t style);

/* Horizontal bands (4-pixel aligned in x) covering every pixel that changes
 * when only the attitude, slip or flag moves. Returns the band count. */
#define ATTITUDE_RENDER_MAX_BANDS 8
size_t attitude_render_dirty_bands(const attitude_view_t *view, gsp_rect_t *out, size_t max);

/* Accumulated render time per layer (base, ladder, card marks, overlay, dynamic); reset on read. */
#define ATTITUDE_RENDER_PROFILE_N 5
void attitude_render_profile_take(uint32_t out_us[ATTITUDE_RENDER_PROFILE_N]);

/* Build the cached layers for the view's style now (otherwise done on the first
 * render). Returns the build time in microseconds on the device, else 0. */
uint32_t attitude_render_prepare(const attitude_view_t *view);

/* Fill every pixel of surface (canvas == screen coordinates). */
void attitude_render(const attitude_view_t *view, const esp_gsp_canvas_surface_t *surface);

#ifdef __cplusplus
}
#endif
