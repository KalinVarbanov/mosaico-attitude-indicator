// SPDX-License-Identifier: Apache-2.0
/* Private drawing toolkit for the attitude renderer: surfaces, anti-aliased
 * primitives, a vector stencil font, rotated text sprites and value noise. */
#pragma once

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "attitude_render.h"

#define SCREEN          ATTITUDE_SCREEN_SIZE
#define CX              240.0f
#define CY              240.0f
#define DEG_TO_RAD      0.01745329252f
#define NO_CLIP         0.0f

typedef struct {
    uint8_t r, g, b;
} rgb_t;

#define RGB(hex) { (uint8_t)((hex) >> 16), (uint8_t)((hex) >> 8), (uint8_t)(hex) }
#define RGBC(hex) ((rgb_t)RGB(hex))     /* As an expression. */

typedef struct {
    uint8_t *pixels;
    size_t stride;
    int x0, y0, x1, y1;     /* Region in screen pixels, half-open. */
    bool rgb888;
    uint8_t *alpha;         /* Layer mode: RGB565 colour plus coverage, stride/2 per row. */
} target_t;

typedef struct {
    float ox, oy, c, s;
} frame_t;

typedef struct {
    float x, y;
} pt_t;

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline uint8_t clamp_u8(float v)
{
    return (uint8_t)(v <= 0.0f ? 0 : (v >= 255.0f ? 255 : (int)(v + 0.5f)));
}

static inline rgb_t mix(rgb_t a, rgb_t b, float t)
{
    return (rgb_t) {
        (uint8_t)(a.r + (b.r - a.r) * t + 0.5f),
        (uint8_t)(a.g + (b.g - a.g) * t + 0.5f),
        (uint8_t)(a.b + (b.b - a.b) * t + 0.5f),
    };
}

static inline rgb_t shade(rgb_t c, float k)
{
    return (rgb_t) { clamp_u8(c.r * k), clamp_u8(c.g * k), clamp_u8(c.b * k) };
}

static inline uint16_t pack565(rgb_t c)
{
    return (uint16_t)(((c.r >> 3) << 11) | ((c.g >> 2) << 5) | (c.b >> 3));
}

static inline rgb_t unpack565(uint16_t v)
{
    const uint8_t r = (uint8_t)((v >> 11) & 0x1f);
    const uint8_t g = (uint8_t)((v >> 5) & 0x3f);
    const uint8_t b = (uint8_t)(v & 0x1f);
    return (rgb_t) { (uint8_t)((r << 3) | (r >> 2)), (uint8_t)((g << 2) | (g >> 4)),
                     (uint8_t)((b << 3) | (b >> 2)) };
}

/* Integer 5/6/5 blend; a256 in 0..256. */
static inline uint16_t blend565(uint16_t dst, uint16_t src, int a256)
{
    const int dr = dst >> 11, dg = (dst >> 5) & 0x3f, db = dst & 0x1f;
    const int sr = src >> 11, sg = (src >> 5) & 0x3f, sb = src & 0x1f;
    return (uint16_t)(((dr + (((sr - dr) * a256) >> 8)) << 11) |
                      ((dg + (((sg - dg) * a256) >> 8)) << 5) |
                      (db + (((sb - db) * a256) >> 8)));
}

static inline uint8_t *pixel_at(const target_t *t, int x, int y)
{
    return t->pixels + (size_t)(y - t->y0) * t->stride + (size_t)(x - t->x0) * (t->rgb888 ? 3 : 2);
}

static inline void put(const target_t *t, int x, int y, rgb_t c)
{
    uint8_t *p = pixel_at(t, x, y);
    if (t->rgb888) {
        p[0] = c.r;
        p[1] = c.g;
        p[2] = c.b;
    } else {
        const uint16_t v = pack565(c);
        memcpy(p, &v, sizeof(v));
    }
}

static inline rgb_t get(const target_t *t, int x, int y)
{
    const uint8_t *p = pixel_at(t, x, y);
    if (t->rgb888) {
        return (rgb_t) { p[0], p[1], p[2] };
    }
    uint16_t v;
    memcpy(&v, p, sizeof(v));
    return unpack565(v);
}

static inline void blend(const target_t *t, int x, int y, rgb_t c, float alpha)
{
    if (alpha <= 0.004f) {
        return;
    }
    if (t->alpha) {
        /* Layer mode: "over" composite of colour and coverage. */
        const size_t idx = (size_t)(y - t->y0) * (t->stride / 2) + (size_t)(x - t->x0);
        uint16_t *p = (uint16_t *)(void *)pixel_at(t, x, y);
        const int a_src = (int)(clampf(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
        const int a_dst = t->alpha[idx];
        const int a_out = a_src + a_dst * (255 - a_src) / 255;
        if (a_out > 0) {
            *p = a_dst == 0 ? pack565(c) : blend565(*p, pack565(c), a_src * 256 / a_out);
        }
        t->alpha[idx] = (uint8_t)a_out;
    } else if (!t->rgb888) {
        uint16_t *p = (uint16_t *)(void *)pixel_at(t, x, y);
        const uint16_t src = pack565(c);
        *p = alpha >= 0.996f ? src : blend565(*p, src, (int)(alpha * 256.0f));
    } else if (alpha >= 0.996f) {
        put(t, x, y, c);
    } else {
        put(t, x, y, mix(get(t, x, y), c, alpha));
    }
}

/* clip_r == NO_CLIP disables clipping; otherwise keep pixels within clip_r of the centre. */
static inline bool inside_clip(float px, float py, float clip_r)
{
    const float dx = px - CX;
    const float dy = py - CY;
    return clip_r <= 0.0f || dx * dx + dy * dy <= clip_r * clip_r;
}

/* Local (u, v) frame, v pointing down at angle 0, rotated counter-clockwise. */
static inline frame_t make_frame(float ox, float oy, float ccw_deg)
{
    return (frame_t) { ox, oy, cosf(ccw_deg * DEG_TO_RAD), sinf(ccw_deg * DEG_TO_RAD) };
}

static inline pt_t to_screen(const frame_t *f, float u, float v)
{
    return (pt_t) { f->ox + u * f->c + v * f->s, f->oy - u * f->s + v * f->c };
}

/* Signed distance to an axis-aligned rounded rectangle (negative inside). */
static inline float sd_rrect(float px, float py, float x0, float y0, float x1, float y1, float r)
{
    const float qx = fabsf(px - (x0 + x1) * 0.5f) - ((x1 - x0) * 0.5f - r);
    const float qy = fabsf(py - (y0 + y1) * 0.5f) - ((y1 - y0) * 0.5f - r);
    const float ox = qx > 0.0f ? qx : 0.0f;
    const float oy = qy > 0.0f ? qy : 0.0f;
    const float in = qx > qy ? qx : qy;
    return sqrtf(ox * ox + oy * oy) + (in < 0.0f ? in : 0.0f) - r;
}

bool clip_box(const target_t *t, float minx, float miny, float maxx, float maxy,
              int *x0, int *y0, int *x1, int *y1);
void fill_convex(const target_t *t, const pt_t *p, int n, rgb_t color, float clip_r);
void stroke_segment(const target_t *t, pt_t a, pt_t b, float width, rgb_t color, float clip_r);
void stroke_segment_a(const target_t *t, pt_t a, pt_t b, float width, rgb_t color, float alpha,
                      float clip_r);
void fill_circle(const target_t *t, pt_t c, float radius, rgb_t color, float alpha);
void stroke_circle(const target_t *t, pt_t c, float radius, float width, rgb_t color);
void stroke_arc(const target_t *t, pt_t c, float radius, float deg0, float deg1, float width,
                rgb_t color, float clip_r);
void fill_bar(const target_t *t, const frame_t *f, float u0, float v0, float u1, float v1,
              rgb_t color, float clip_r);
void fill_poly_frame(const target_t *t, const frame_t *f, const float *uv, int n, rgb_t color,
                     float clip_r);
void fill_rrect(const target_t *t, float x0, float y0, float x1, float y1, float r, rgb_t color,
                float alpha);
void stroke_rrect(const target_t *t, float x0, float y0, float x1, float y1, float r, float width,
                  rgb_t color);

/* ---- Stencil font ---- */

typedef struct {
    float h;            /* Cap height in pixels. */
    float stroke;       /* Stroke width in pixels. */
    float aspect;       /* Horizontal scale: 1 normal, < 1 condensed. */
} font_t;

/* Text is UTF-8: ASCII letters, digits, ". - + / : °" and the Cyrillic capitals
 * used on Soviet instruments. Unknown characters render as spaces. */
float text_width(const char *text, const font_t *font);
void draw_text(const target_t *t, const frame_t *f, const char *text, float cu, float cv,
               const font_t *font, rgb_t color, float clip_r);
/* Screen-aligned text: align -1 left, 0 centre, 1 right of x. */
void draw_label(const target_t *t, const char *text, float x, float y, int align,
                const font_t *font, rgb_t color);

/* Pre-rendered text coverage at 2x, drawn rotated with bilinear sampling. */
typedef struct {
    int w, h;
    uint8_t *a;
} sprite_t;

bool sprite_build(sprite_t *sprite, const char *text, const font_t *font);
void sprite_free(sprite_t *sprite);
void draw_sprite(const target_t *t, const frame_t *f, const sprite_t *sprite, float cu, float cv,
                 rgb_t color, float clip_r);

/* ---- Noise ---- */

static inline uint32_t hash2(int x, int y, uint32_t seed)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static inline float hash01(int x, int y, uint32_t seed)
{
    return (float)(hash2(x, y, seed) >> 8) * (1.0f / 16777216.0f);
}

float value_noise(float x, float y, uint32_t seed);
/* Fractal sum, 0..1, with the coarsest feature size `base` pixels. */
float fbm(float x, float y, float base, int octaves, uint32_t seed);

/* Small deterministic generator for scratches and dust. */
typedef struct {
    uint32_t s;
} rng_t;

static inline float rng_next(rng_t *r)
{
    r->s ^= r->s << 13;
    r->s ^= r->s >> 17;
    r->s ^= r->s << 5;
    return (float)(r->s >> 8) * (1.0f / 16777216.0f);
}

static inline float rng_range(rng_t *r, float lo, float hi)
{
    return lo + (hi - lo) * rng_next(r);
}

static inline float rng_gauss(rng_t *r)
{
    return (rng_next(r) + rng_next(r) + rng_next(r) + rng_next(r) - 2.0f) * 1.7320508f;
}
