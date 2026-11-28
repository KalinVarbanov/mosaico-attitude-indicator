// SPDX-License-Identifier: Apache-2.0
#include "attitude_render.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Per-layer render time (device only), read by app_attitude's perf log. */
static int64_t prof_acc_us[ATTITUDE_RENDER_PROFILE_N];
#ifdef ESP_PLATFORM
#include "esp_timer.h"
#define PROF_MARK(i) do { \
        const int64_t now_ = esp_timer_get_time(); \
        if ((i) > 0) { prof_acc_us[(i) - 1] += now_ - prof_last_us; } \
        prof_last_us = now_; \
    } while (0)
static int64_t prof_last_us;
#else
#define PROF_MARK(i) do { } while (0)
#endif

/* Geometry in native 480x480 pixels (matches the confirmed design). */
#define CX              240.0f
#define CY              240.0f
#define FACE_R          200.0f
#define BEZEL_R         228.0f
#define RING_OUTER_R    222.0f
#define RING_INNER_R    203.0f
#define RING_W          3.0f
#define PX_PER_DEG      5.0f
#define HORIZON_W       3.0f
#define LADDER_MAX_DEG  90
#define LADDER_GROW_DEG 30      /* Lines stop widening beyond this angle. */
#define LADDER_STEP_DEG 5
#define DIGIT_H         14.0f
#define DIGIT_STROKE    2.2f
#define DEG_TO_RAD      0.01745329252f

/* Clip radii: the ladder stays clear of the bank scale and the slip tube. */
#define NO_CLIP         0.0f
#define FACE_CLIP       FACE_R
#define LADDER_CLIP_R   136.0f

/* Inclinometer tube: an arc whose centre of curvature lies above the face. */
#define TUBE_CY         152.0f
#define TUBE_R          260.0f
#define TUBE_HALF_W     11.0f
#define TUBE_HALF_DEG   15.0f
#define TUBE_WIRE_PX    12.0f
#define BALL_R          9.0f
#define BALL_MAX_RAD    0.20f

#define SCREW_R         10.0f
#define SCREW_INSET     30.0f

/* Everything that moves stays within the face plus its anti-aliased edge. */
#define DIRTY_R         (FACE_R + 2.0f)

size_t attitude_render_dirty_bands(gsp_rect_t *out, size_t max)
{
    if (!out || max == 0) {
        return 0;
    }
    const int top = (int)floorf(CY - DIRTY_R);
    const int bottom = (int)ceilf(CY + DIRTY_R);
    const int height = bottom - top;
    size_t n = 0;
    for (size_t i = 0; i < max; ++i) {
        const int y0 = top + (int)((long)height * (long)i / (long)max);
        const int y1 = top + (int)((long)height * (long)(i + 1) / (long)max);
        if (y1 <= y0) {
            continue;
        }
        /* Widest row of the band is the one nearest the centre. */
        float dy = 0.0f;
        if ((float)y1 <= CY) {
            dy = CY - (float)y1;
        } else if ((float)y0 >= CY) {
            dy = (float)y0 - CY;
        }
        const float half = sqrtf(fmaxf(0.0f, DIRTY_R * DIRTY_R - dy * dy));
        int x0 = (int)floorf(CX - half) & ~3;
        int x1 = ((int)ceilf(CX + half) + 3) & ~3;
        if (x0 < 0) {
            x0 = 0;
        }
        if (x1 > ATTITUDE_SCREEN_SIZE) {
            x1 = ATTITUDE_SCREEN_SIZE;
        }
        out[n++] = (gsp_rect_t) { x0, y0, x1, y1 };
    }
    return n;
}

typedef struct {
    uint8_t r, g, b;
} rgb_t;

typedef struct {
    rgb_t panel, bezel, ring, sky, ground, ladder_sky, ladder_ground, horizon;
    rgb_t marks, zero_index, sky_pointer, aircraft, screw, tube, tube_line, ball;
    bool inner_ring;
} palette_t;

#define RGB(hex) { (uint8_t)((hex) >> 16), (uint8_t)((hex) >> 8), (uint8_t)(hex) }

static const palette_t palettes[ATTITUDE_THEME_COUNT] = {
    [ATTITUDE_THEME_STANDARD] = {
        .panel = RGB(0x161616), .bezel = RGB(0x0b0b0b), .ring = RGB(0x2c2c2c),
        .sky = RGB(0x3a86c8), .ground = RGB(0x8b5a2b),
        .ladder_sky = RGB(0xffffff), .ladder_ground = RGB(0xffffff), .horizon = RGB(0xffffff),
        .marks = RGB(0xffffff), .zero_index = RGB(0xffffff), .sky_pointer = RGB(0xffffff),
        .aircraft = RGB(0xf5a623), .screw = RGB(0x3a3a3a),
        .tube = RGB(0x101010), .tube_line = RGB(0x555555), .ball = RGB(0xf2f2f2),
        .inner_ring = false,
    },
    [ATTITUDE_THEME_NIGHT] = {
        .panel = RGB(0x000000), .bezel = RGB(0x000000), .ring = RGB(0xf2e2b3),
        .sky = RGB(0xee8636), .ground = RGB(0x000000),
        .ladder_sky = RGB(0x1a0f05), .ladder_ground = RGB(0xf2e2b3), .horizon = RGB(0xf2e2b3),
        .marks = RGB(0xf2e2b3), .zero_index = RGB(0xee8636), .sky_pointer = RGB(0x1a0f05),
        .aircraft = RGB(0xf2e2b3), .screw = RGB(0x1e1e1e),
        .tube = RGB(0x000000), .tube_line = RGB(0xf2e2b3), .ball = RGB(0xee8636),
        .inner_ring = true,
    },
};

static const rgb_t flag_red = RGB(0xc8102e);
static const rgb_t flag_text = RGB(0xffffff);

/* ---------- Surface access ------------------------------------------------ */

typedef struct {
    uint8_t *pixels;
    size_t stride;
    int x0, y0, x1, y1;     /* Region in screen pixels, half-open. */
    bool rgb888;
    uint8_t *alpha;         /* Layer mode: RGB565 colour plus coverage, same stride/2. */
} target_t;

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline rgb_t mix(rgb_t a, rgb_t b, float t)
{
    return (rgb_t) {
        (uint8_t)(a.r + (b.r - a.r) * t + 0.5f),
        (uint8_t)(a.g + (b.g - a.g) * t + 0.5f),
        (uint8_t)(a.b + (b.b - a.b) * t + 0.5f),
    };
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
        const uint16_t v = (uint16_t)(((c.r >> 3) << 11) | ((c.g >> 2) << 5) | (c.b >> 3));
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
    const uint8_t r = (uint8_t)((v >> 11) & 0x1f);
    const uint8_t g = (uint8_t)((v >> 5) & 0x3f);
    const uint8_t b = (uint8_t)(v & 0x1f);
    return (rgb_t) { (uint8_t)((r << 3) | (r >> 2)), (uint8_t)((g << 2) | (g >> 4)),
                     (uint8_t)((b << 3) | (b >> 2)) };
}

static inline uint16_t pack565(rgb_t c)
{
    return (uint16_t)(((c.r >> 3) << 11) | ((c.g >> 2) << 5) | (c.b >> 3));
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

static inline void blend(const target_t *t, int x, int y, rgb_t c, float alpha)
{
    if (alpha <= 0.004f) {
        return;
    }
    if (t->alpha) {
        /* Layer mode: "over" composite of colour and coverage. */
        const size_t idx = (size_t)(y - t->y0) * (t->stride / 2) + (size_t)(x - t->x0);
        uint16_t *p = (uint16_t *)(void *)pixel_at(t, x, y);
        const int a_src = (int)(alpha * 255.0f + 0.5f);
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

/* Clip a float bounding box to the region; false when empty. */
static bool clip_box(const target_t *t, float minx, float miny, float maxx, float maxy,
                     int *x0, int *y0, int *x1, int *y1)
{
    *x0 = (int)floorf(minx) - 1;
    *y0 = (int)floorf(miny) - 1;
    *x1 = (int)ceilf(maxx) + 1;
    *y1 = (int)ceilf(maxy) + 1;
    if (*x0 < t->x0) {
        *x0 = t->x0;
    }
    if (*y0 < t->y0) {
        *y0 = t->y0;
    }
    if (*x1 > t->x1) {
        *x1 = t->x1;
    }
    if (*y1 > t->y1) {
        *y1 = t->y1;
    }
    return *x0 < *x1 && *y0 < *y1;
}

/* clip_r == NO_CLIP disables clipping; otherwise keep pixels within clip_r of the centre. */
static inline bool inside_clip(float px, float py, float clip_r)
{
    const float dx = px - CX;
    const float dy = py - CY;
    return clip_r <= 0.0f || dx * dx + dy * dy <= clip_r * clip_r;
}

/* ---------- Frames: local (u, v) -> screen, rotated counter-clockwise ------ */

typedef struct {
    float ox, oy, c, s;
} frame_t;

typedef struct {
    float x, y;
} pt_t;

static frame_t make_frame(float ox, float oy, float ccw_deg)
{
    return (frame_t) { ox, oy, cosf(ccw_deg * DEG_TO_RAD), sinf(ccw_deg * DEG_TO_RAD) };
}

static inline pt_t to_screen(const frame_t *f, float u, float v)
{
    return (pt_t) { f->ox + u * f->c + v * f->s, f->oy - u * f->s + v * f->c };
}

/* ---------- Anti-aliased primitives --------------------------------------- */

static void fill_convex(const target_t *t, const pt_t *p, int n, rgb_t color, float clip_r)
{
    float minx = p[0].x, maxx = p[0].x, miny = p[0].y, maxy = p[0].y;
    float area = 0.0f;
    for (int i = 0; i < n; ++i) {
        const pt_t a = p[i];
        const pt_t b = p[(i + 1) % n];
        area += a.x * b.y - b.x * a.y;
        minx = fminf(minx, a.x);
        maxx = fmaxf(maxx, a.x);
        miny = fminf(miny, a.y);
        maxy = fmaxf(maxy, a.y);
    }
    int x0, y0, x1, y1;
    if (n < 3 || n > 8 || !clip_box(t, minx, miny, maxx, maxy, &x0, &y0, &x1, &y1)) {
        return;
    }
    const float sign = area >= 0.0f ? 1.0f : -1.0f;
    float ea[8], eb[8], ec[8];
    for (int i = 0; i < n; ++i) {
        const pt_t a = p[i];
        const pt_t b = p[(i + 1) % n];
        float nx = -(b.y - a.y) * sign;
        float ny = (b.x - a.x) * sign;
        const float len = sqrtf(nx * nx + ny * ny);
        if (len < 1e-6f) {
            nx = ny = 0.0f;
        } else {
            nx /= len;
            ny /= len;
        }
        /* Inside is positive for either winding; distances are in pixels. */
        ea[i] = nx;
        eb[i] = ny;
        ec[i] = -(nx * a.x + ny * a.y);
    }
    for (int y = y0; y < y1; ++y) {
        const float py = (float)y + 0.5f;
        /* Row span where every edge distance is >= -0.5 (coverage > 0). */
        float lo = (float)x0;
        float hi = (float)x1;
        bool empty = false;
        for (int i = 0; i < n; ++i) {
            const float k = eb[i] * py + ec[i] + 0.5f;     /* ea*px + k >= 0 */
            if (ea[i] > 1e-6f) {
                lo = fmaxf(lo, -k / ea[i] - 0.5f);
            } else if (ea[i] < -1e-6f) {
                hi = fminf(hi, -k / ea[i] + 0.5f);
            } else if (k < 0.0f) {
                empty = true;
            }
        }
        if (empty || lo > hi) {
            continue;
        }
        int xa = (int)floorf(lo);
        int xb = (int)ceilf(hi) + 1;
        if (xa < x0) {
            xa = x0;
        }
        if (xb > x1) {
            xb = x1;
        }
        for (int x = xa; x < xb; ++x) {
            const float px = (float)x + 0.5f;
            float m = 1e9f;
            for (int i = 0; i < n; ++i) {
                m = fminf(m, ea[i] * px + eb[i] * py + ec[i]);
            }
            const float cov = clampf(m + 0.5f, 0.0f, 1.0f);
            if (cov > 0.0f && inside_clip(px, py, clip_r)) {
                blend(t, x, y, color, cov);
            }
        }
    }
}

static void stroke_segment(const target_t *t, pt_t a, pt_t b, float width, rgb_t color,
                           float clip_r)
{
    const float r = width * 0.5f;
    int x0, y0, x1, y1;
    if (!clip_box(t, fminf(a.x, b.x) - r, fminf(a.y, b.y) - r, fmaxf(a.x, b.x) + r,
                  fmaxf(a.y, b.y) + r, &x0, &y0, &x1, &y1)) {
        return;
    }
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float len2 = dx * dx + dy * dy;
    const float inv_len2 = len2 > 1e-6f ? 1.0f / len2 : 0.0f;
    /* Squared-distance thresholds: sqrt only for edge pixels. */
    const float out2 = (r + 0.5f) * (r + 0.5f);
    const float in2 = r > 0.5f ? (r - 0.5f) * (r - 0.5f) : -1.0f;
    for (int y = y0; y < y1; ++y) {
        const float py = (float)y + 0.5f;
        for (int x = x0; x < x1; ++x) {
            const float px = (float)x + 0.5f;
            const float h = clampf(((px - a.x) * dx + (py - a.y) * dy) * inv_len2, 0.0f, 1.0f);
            const float ex = px - (a.x + dx * h);
            const float ey = py - (a.y + dy * h);
            const float d2 = ex * ex + ey * ey;
            if (d2 >= out2) {
                continue;
            }
            const float cov = d2 <= in2 ? 1.0f : clampf(r - sqrtf(d2) + 0.5f, 0.0f, 1.0f);
            if (cov > 0.0f && inside_clip(px, py, clip_r)) {
                blend(t, x, y, color, cov);
            }
        }
    }
}

static void fill_circle(const target_t *t, pt_t c, float radius, rgb_t color)
{
    int x0, y0, x1, y1;
    if (!clip_box(t, c.x - radius, c.y - radius, c.x + radius, c.y + radius, &x0, &y0, &x1, &y1)) {
        return;
    }
    for (int y = y0; y < y1; ++y) {
        const float dy = (float)y + 0.5f - c.y;
        for (int x = x0; x < x1; ++x) {
            const float dx = (float)x + 0.5f - c.x;
            blend(t, x, y, color, clampf(radius - sqrtf(dx * dx + dy * dy) + 0.5f, 0.0f, 1.0f));
        }
    }
}

/* Quad for a straight bar in a frame: u in [u0, u1], v in [v0, v1]. */
static void fill_bar(const target_t *t, const frame_t *f, float u0, float v0, float u1, float v1,
                     rgb_t color, float clip_r)
{
    const pt_t q[4] = {
        to_screen(f, u0, v0), to_screen(f, u1, v0), to_screen(f, u1, v1), to_screen(f, u0, v1),
    };
    fill_convex(t, q, 4, color, clip_r);
}

static void fill_triangle(const target_t *t, const frame_t *f, const float uv[6], rgb_t color,
                          float clip_r)
{
    const pt_t q[3] = {
        to_screen(f, uv[0], uv[1]), to_screen(f, uv[2], uv[3]), to_screen(f, uv[4], uv[5]),
    };
    fill_convex(t, q, 3, color, clip_r);
}

/* ---------- Stencil font: strokes in a 0.6 x 1.0 glyph box, y down ---------- */

/* Glyph strokes are generated once (no trigonometry per frame) and cached as
 * unit-box segments. Only the render task touches the cache. */
#define GLYPH_CHARS     "0123456789GYRO"
#define GLYPH_MAX_SEGS  320

typedef struct {
    bool built;
    uint16_t start[128];
    uint8_t count[128];
    uint16_t used;
    float seg[GLYPH_MAX_SEGS][4];
} glyph_cache_t;

static glyph_cache_t glyph_cache;

typedef struct {
    unsigned char ch;   /* Glyph being recorded. */
} pen_t;

static void pen_line(const pen_t *p, float ax, float ay, float bx, float by)
{
    glyph_cache_t *g = &glyph_cache;
    if (g->used >= GLYPH_MAX_SEGS) {
        return;
    }
    float *s = g->seg[g->used++];
    s[0] = ax;
    s[1] = ay;
    s[2] = bx;
    s[3] = by;
    ++g->count[p->ch];
}

/* Elliptic arc from deg0 to deg1 (clockwise on screen when increasing). */
static void pen_arc(const pen_t *p, float cx, float cy, float rx, float ry,
                    float deg0, float deg1, int steps)
{
    float px = cx + rx * cosf(deg0 * DEG_TO_RAD);
    float py = cy + ry * sinf(deg0 * DEG_TO_RAD);
    for (int i = 1; i <= steps; ++i) {
        const float a = (deg0 + (deg1 - deg0) * (float)i / (float)steps) * DEG_TO_RAD;
        const float nx = cx + rx * cosf(a);
        const float ny = cy + ry * sinf(a);
        pen_line(p, px, py, nx, ny);
        px = nx;
        py = ny;
    }
}

static void pen_glyph(const pen_t *p, char ch)
{
    switch (ch) {
    case '0':
        pen_arc(p, 0.30f, 0.50f, 0.27f, 0.47f, 0.0f, 360.0f, 16);
        break;
    case '1':
        pen_line(p, 0.32f, 0.0f, 0.32f, 1.0f);
        pen_line(p, 0.32f, 0.0f, 0.12f, 0.17f);
        break;
    case '2':
        pen_arc(p, 0.30f, 0.28f, 0.26f, 0.26f, 180.0f, 390.0f, 10);
        pen_line(p, 0.525f, 0.41f, 0.04f, 1.0f);
        pen_line(p, 0.04f, 1.0f, 0.58f, 1.0f);
        break;
    case '3':
        pen_arc(p, 0.30f, 0.26f, 0.24f, 0.24f, 200.0f, 450.0f, 10);
        pen_arc(p, 0.30f, 0.74f, 0.27f, 0.26f, 270.0f, 520.0f, 10);
        break;
    case '4':
        pen_line(p, 0.44f, 1.0f, 0.44f, 0.0f);
        pen_line(p, 0.44f, 0.0f, 0.02f, 0.68f);
        pen_line(p, 0.02f, 0.68f, 0.60f, 0.68f);
        break;
    case '5':
        pen_line(p, 0.55f, 0.0f, 0.10f, 0.0f);
        pen_line(p, 0.10f, 0.0f, 0.07f, 0.44f);
        pen_arc(p, 0.30f, 0.68f, 0.27f, 0.30f, 235.0f, 520.0f, 12);
        break;
    case '6':
        pen_arc(p, 0.30f, 0.70f, 0.27f, 0.29f, 0.0f, 360.0f, 14);
        pen_line(p, 0.04f, 0.66f, 0.42f, 0.0f);
        break;
    case '7':
        pen_line(p, 0.02f, 0.0f, 0.58f, 0.0f);
        pen_line(p, 0.58f, 0.0f, 0.20f, 1.0f);
        break;
    case '8':
        pen_arc(p, 0.30f, 0.25f, 0.22f, 0.24f, 0.0f, 360.0f, 12);
        pen_arc(p, 0.30f, 0.73f, 0.27f, 0.27f, 0.0f, 360.0f, 14);
        break;
    case '9':
        pen_arc(p, 0.30f, 0.30f, 0.27f, 0.29f, 0.0f, 360.0f, 14);
        pen_line(p, 0.56f, 0.34f, 0.18f, 1.0f);
        break;
    case 'G':
        pen_arc(p, 0.31f, 0.50f, 0.28f, 0.47f, 320.0f, 30.0f, 16);
        pen_line(p, 0.34f, 0.57f, 0.59f, 0.57f);
        pen_line(p, 0.59f, 0.57f, 0.59f, 0.80f);
        break;
    case 'Y':
        pen_line(p, 0.02f, 0.0f, 0.30f, 0.48f);
        pen_line(p, 0.58f, 0.0f, 0.30f, 0.48f);
        pen_line(p, 0.30f, 0.48f, 0.30f, 1.0f);
        break;
    case 'R':
        pen_line(p, 0.06f, 1.0f, 0.06f, 0.0f);
        pen_line(p, 0.06f, 0.0f, 0.34f, 0.0f);
        pen_arc(p, 0.34f, 0.25f, 0.25f, 0.25f, 270.0f, 450.0f, 8);
        pen_line(p, 0.34f, 0.50f, 0.06f, 0.50f);
        pen_line(p, 0.30f, 0.50f, 0.58f, 1.0f);
        break;
    case 'O':
        pen_arc(p, 0.30f, 0.50f, 0.29f, 0.47f, 0.0f, 360.0f, 18);
        break;
    default:
        break;
    }
}

#define GLYPH_W     0.6f
#define GLYPH_GAP   0.25f

static void build_glyph_cache(void)
{
    glyph_cache_t *g = &glyph_cache;
    if (g->built) {
        return;
    }
    for (const char *c = GLYPH_CHARS; *c; ++c) {
        const pen_t pen = { .ch = (unsigned char)*c };
        g->start[pen.ch] = g->used;
        g->count[pen.ch] = 0;
        pen_glyph(&pen, *c);
    }
    g->built = true;
}

/* Draw text centred on (cu, cv) in frame f. */
static void draw_text(const target_t *t, const frame_t *f, const char *text, float cu, float cv,
                      float h, float width, rgb_t color, float clip_r)
{
    const size_t n = strlen(text);
    if (n == 0) {
        return;
    }
    const float total = ((float)n * GLYPH_W + (float)(n - 1) * GLYPH_GAP) * h;
    /* Cull the whole label against the region and the clip circle first. */
    const pt_t centre = to_screen(f, cu, cv);
    const float reach = total * 0.5f + h + width;
    if (centre.x + reach < (float)t->x0 || centre.x - reach > (float)t->x1 ||
            centre.y + reach < (float)t->y0 || centre.y - reach > (float)t->y1) {
        return;
    }
    if (clip_r > 0.0f) {
        const float dx = centre.x - CX;
        const float dy = centre.y - CY;
        const float lim = clip_r + reach;
        if (dx * dx + dy * dy > lim * lim) {
            return;
        }
    }
    build_glyph_cache();
    float u0 = cu - total * 0.5f;
    const float v0 = cv - h * 0.5f;
    for (size_t i = 0; i < n; ++i) {
        const unsigned char ch = (unsigned char)text[i];
        if (ch < 128) {
            const float (*seg)[4] = &glyph_cache.seg[glyph_cache.start[ch]];
            for (unsigned k = 0; k < glyph_cache.count[ch]; ++k) {
                stroke_segment(t, to_screen(f, u0 + seg[k][0] * h, v0 + seg[k][1] * h),
                               to_screen(f, u0 + seg[k][2] * h, v0 + seg[k][3] * h),
                               width, color, clip_r);
            }
        }
        u0 += (GLYPH_W + GLYPH_GAP) * h;
    }
}

/* ---------- Instrument layers --------------------------------------------- */

typedef struct {
    float s, c, pitch_px;
} card_t;

static rgb_t card_color(const palette_t *pal, float v)
{
    rgb_t base = mix(pal->sky, pal->ground, clampf(v + 0.5f, 0.0f, 1.0f));
    const float line = clampf(HORIZON_W * 0.5f - fabsf(v) + 0.5f, 0.0f, 1.0f);
    return line > 0.0f ? mix(base, pal->horizon, line) : base;
}

static rgb_t case_color(const palette_t *pal, float r)
{
    rgb_t c = mix(pal->panel, pal->bezel, clampf(BEZEL_R - r + 0.5f, 0.0f, 1.0f));
    c = mix(c, pal->ring, clampf(RING_W * 0.5f - fabsf(r - RING_OUTER_R) + 0.5f, 0.0f, 1.0f));
    if (pal->inner_ring) {
        c = mix(c, pal->ring, clampf(RING_W * 0.5f - fabsf(r - RING_INNER_R) + 0.5f, 0.0f, 1.0f));
    }
    return c;
}

/* Card colours across the anti-aliased horizon band, |v| < HORIZON_BAND. */
#define HORIZON_BAND    2.0f
#define HORIZON_STEPS   8       /* Samples per pixel of v. */
#define HORIZON_LUT_N   ((int)(2.0f * HORIZON_BAND * HORIZON_STEPS) + 1)

/* The case, bezel and rings never move: one RGB565 screen per theme, built on
 * first use (render task only). NULL when memory is short; callers fall back. */
static uint16_t *case_caches[ATTITUDE_THEME_COUNT];
static bool case_cache_failed[ATTITUDE_THEME_COUNT];

static const uint16_t *case_cache_get(const palette_t *pal)
{
    const size_t theme = (size_t)(pal - palettes);
    if (theme >= ATTITUDE_THEME_COUNT || case_cache_failed[theme]) {
        return NULL;
    }
    if (!case_caches[theme]) {
        uint16_t *buf = malloc(sizeof(uint16_t) * ATTITUDE_SCREEN_SIZE * ATTITUDE_SCREEN_SIZE);
        if (!buf) {
            case_cache_failed[theme] = true;
            return NULL;
        }
        for (int y = 0; y < ATTITUDE_SCREEN_SIZE; ++y) {
            const float fy = (float)y + 0.5f - CY;
            for (int x = 0; x < ATTITUDE_SCREEN_SIZE; ++x) {
                const float fx = (float)x + 0.5f - CX;
                buf[y * ATTITUDE_SCREEN_SIZE + x] = pack565(case_color(pal, sqrtf(fx * fx + fy * fy)));
            }
        }
        case_caches[theme] = buf;
    }
    return case_caches[theme];
}

static inline rgb_t unpack565(uint16_t v)
{
    const uint8_t r = (uint8_t)((v >> 11) & 0x1f);
    const uint8_t g = (uint8_t)((v >> 5) & 0x3f);
    const uint8_t b = (uint8_t)(v & 0x1f);
    return (rgb_t) { (uint8_t)((r << 3) | (r >> 2)), (uint8_t)((g << 2) | (g >> 4)),
                     (uint8_t)((b << 3) | (b >> 2)) };
}

#define FIX_ONE         65536.0f

/* Solid run with 32-bit stores where alignment allows. */
static inline void fill565(uint16_t *p, int n, uint16_t c)
{
    if (n <= 0) {
        return;
    }
    if (((uintptr_t)p & 2u) != 0) {
        *p++ = c;
        --n;
    }
    uint32_t *w = (uint32_t *)(void *)p;
    const uint32_t cc = ((uint32_t)c << 16) | c;
    for (; n >= 2; n -= 2) {
        *w++ = cc;
    }
    if (n) {
        *(uint16_t *)(void *)w = c;
    }
}

/* Number of k in [0, n) with v0 + step*k <= limit, for step > 0 (exact). */
static int count_le(int64_t v0, int64_t step, int64_t limit, int n)
{
    if (v0 > limit) {
        return 0;
    }
    const int64_t k = (limit - v0) / step + 1;
    return k < n ? (int)k : n;
}

/* One interior row run of the card: sky, the anti-aliased horizon band and
 * ground, with the band crossings solved exactly in fixed point. */
static void card_run_565(uint16_t *p, int n, int32_t v0, int32_t step, int32_t band,
                         const uint16_t *lut, uint16_t sky565, uint16_t ground565)
{
    uint16_t first = sky565;
    uint16_t last = ground565;
    int64_t v = v0;
    int64_t s = step;
    int64_t lo = -band;     /* first colour while v <= lo */
    int64_t hi = band;      /* last colour once v >= hi */
    if (s < 0) {
        /* Walk the mirrored problem: negate v so it increases along the run. */
        first = ground565;
        last = sky565;
        v = -v;
        s = -s;
    }
    if (s == 0) {
        if (v <= lo) {
            fill565(p, n, first);
        } else if (v >= hi) {
            fill565(p, n, last);
        } else {
            const int32_t vv = step < 0 ? (int32_t) - v : (int32_t)v;
            fill565(p, n, lut[((vv + band) * HORIZON_STEPS + 32768) >> 16]);
        }
        return;
    }
    const int k1 = count_le(v, s, lo, n);           /* first-colour pixels */
    const int k2 = count_le(v, s, hi - 1, n);       /* pixels with v < hi */
    fill565(p, k1, first);
    for (int k = k1; k < k2; ++k) {
        const int64_t vk = v + s * k;
        const int32_t vv = step < 0 ? (int32_t) - vk : (int32_t)vk;
        p[k] = lut[((vv + band) * HORIZON_STEPS + 32768) >> 16];
    }
    fill565(p + k2, n - k2, last);
}

/* RGB565 base pass: fixed-point card interior, cached case outside the face. */
static void draw_base_565(const target_t *t, const palette_t *pal, const card_t *card,
                          const uint16_t *cache, const uint16_t *lut,
                          uint16_t sky565, uint16_t ground565)
{
    const float inner2 = (FACE_R - 1.0f) * (FACE_R - 1.0f);
    const float outer2 = (FACE_R + 1.0f) * (FACE_R + 1.0f);
    const int32_t band = (int32_t)(HORIZON_BAND * FIX_ONE);
    const int32_t step = (int32_t)(card->s * FIX_ONE);
    for (int y = t->y0; y < t->y1; ++y) {
        const float fy = (float)y + 0.5f - CY;
        uint16_t *row = (uint16_t *)(void *)pixel_at(t, t->x0, y);
        const uint16_t *case_row = cache + (size_t)y * ATTITUDE_SCREEN_SIZE;
        int xs = t->x1;
        int xe = t->x0 - 1;
        if (fy * fy < inner2) {
            const float half = sqrtf(inner2 - fy * fy);
            xs = (int)ceilf(CX - half - 0.5f);
            xe = (int)floorf(CX + half - 0.5f);
        }
        const float fy2 = fy * fy;
        const float row_v = fy * card->c - card->pitch_px;
        for (int x = t->x0; x < t->x1; ++x) {
            if (x >= xs && x <= xe) {
                const int run_end = xe < t->x1 - 1 ? xe : t->x1 - 1;
                int32_t v = (int32_t)((((float)x + 0.5f - CX) * card->s + row_v) * FIX_ONE);
                uint16_t *p = row + (x - t->x0);
                card_run_565(p, run_end - x + 1, v, step, band, lut, sky565, ground565);
                x = run_end;
                continue;
            }
            const float fx = (float)x + 0.5f - CX;
            const float d2 = fx * fx + fy2;
            if (d2 >= outer2) {
                row[x - t->x0] = case_row[x];
            } else {
                const float r = sqrtf(d2);
                const float v = fx * card->s + row_v;
                row[x - t->x0] = pack565(mix(unpack565(case_row[x]), card_color(pal, v),
                                             clampf(FACE_R - r + 0.5f, 0.0f, 1.0f)));
            }
        }
    }
}

/* Base pass: case, bezel, rings and the sky/ground card with its horizon. */
static void draw_base(const target_t *t, const palette_t *pal, const card_t *card)
{
    const float inner2 = (FACE_R - 1.0f) * (FACE_R - 1.0f);
    const float outer2 = (FACE_R + 1.0f) * (FACE_R + 1.0f);
    uint16_t lut[HORIZON_LUT_N];
    rgb_t lut_rgb[HORIZON_LUT_N];
    for (int i = 0; i < HORIZON_LUT_N; ++i) {
        lut_rgb[i] = card_color(pal, (float)i / HORIZON_STEPS - HORIZON_BAND);
        lut[i] = pack565(lut_rgb[i]);
    }
    const uint16_t sky565 = pack565(pal->sky);
    const uint16_t ground565 = pack565(pal->ground);
    const uint16_t *cache = t->rgb888 ? NULL : case_cache_get(pal);
    if (cache) {
        draw_base_565(t, pal, card, cache, lut, sky565, ground565);
        return;
    }
    for (int y = t->y0; y < t->y1; ++y) {
        const float fy = (float)y + 0.5f - CY;
        /* Interior span of the face on this row: solid card, no per-pixel radius. */
        int xs = t->x1;
        int xe = t->x0 - 1;
        if (fy * fy < inner2) {
            const float half = sqrtf(inner2 - fy * fy);
            xs = (int)ceilf(CX - half - 0.5f);
            xe = (int)floorf(CX + half - 0.5f);
        }
        float fx = (float)t->x0 + 0.5f - CX;
        /* Card-space vertical coordinate steps linearly along the row. */
        float v = fx * card->s + fy * card->c - card->pitch_px;
        for (int x = t->x0; x < t->x1; ++x, fx += 1.0f, v += card->s) {
            if (x >= xs && x <= xe) {
                if (!t->rgb888) {
                    /* Fast path for the bulk of the frame. */
                    uint16_t *p = (uint16_t *)(void *)pixel_at(t, x, y);
                    const int run_end = xe < t->x1 - 1 ? xe : t->x1 - 1;
                    for (; x <= run_end; ++x, fx += 1.0f, v += card->s) {
                        if (v <= -HORIZON_BAND) {
                            *p++ = sky565;
                        } else if (v >= HORIZON_BAND) {
                            *p++ = ground565;
                        } else {
                            *p++ = lut[(int)((v + HORIZON_BAND) * HORIZON_STEPS + 0.5f)];
                        }
                    }
                    /* Step back: the outer loop increments once more. */
                    --x;
                    fx -= 1.0f;
                    v -= card->s;
                } else {
                    put(t, x, y, card_color(pal, v));
                }
                continue;
            }
            const float d2 = fx * fx + fy * fy;
            if (d2 <= inner2) {
                put(t, x, y, card_color(pal, v));
            } else {
                const float r = sqrtf(d2);
                const rgb_t outside = case_color(pal, r);
                if (d2 >= outer2) {
                    put(t, x, y, outside);
                } else {
                    put(t, x, y, mix(outside, card_color(pal, v),
                                     clampf(FACE_R - r + 0.5f, 0.0f, 1.0f)));
                }
            }
        }
    }
}

/* Ladder labels "10".."90" pre-rendered at 2x into coverage bitmaps, then
 * sampled rotated (bilinear) instead of stroking every glyph each frame. */
#define LABEL_SCALE     2
#define LABEL_W         60
#define LABEL_H         40
#define LABEL_COUNT     (LADDER_MAX_DEG / 10 + 1)

typedef struct {
    bool built;
    bool failed;
    uint8_t a[LABEL_COUNT][LABEL_H][LABEL_W];
} label_cache_t;

static label_cache_t *label_cache;

static bool build_label_cache(void)
{
    if (label_cache) {
        return label_cache->built;
    }
    label_cache = calloc(1, sizeof(*label_cache));
    if (!label_cache) {
        return false;
    }
    static uint16_t scratch[LABEL_H * LABEL_W];
    const rgb_t white = { 255, 255, 255 };
    for (int i = 1; i < LABEL_COUNT; ++i) {
        const target_t layer = {
            .pixels = (uint8_t *)scratch,
            .stride = LABEL_W * sizeof(uint16_t),
            .x0 = 0, .y0 = 0, .x1 = LABEL_W, .y1 = LABEL_H,
            .alpha = &label_cache->a[i][0][0],
        };
        const frame_t f = make_frame(LABEL_W * 0.5f, LABEL_H * 0.5f, 0.0f);
        const char text[3] = { (char)('0' + i), '0', '\0' };
        draw_text(&layer, &f, text, 0.0f, 0.0f, DIGIT_H * LABEL_SCALE,
                  DIGIT_STROKE * LABEL_SCALE, white, NO_CLIP);
    }
    label_cache->built = true;
    return true;
}

static void draw_label(const target_t *t, const frame_t *f, int index, float cu, float cv,
                       rgb_t color, float clip_r)
{
    if (index <= 0 || index >= LABEL_COUNT) {
        return;
    }
    const uint8_t (*bmp)[LABEL_W] = label_cache->a[index];
    const pt_t c = to_screen(f, cu, cv);
    const float reach = 0.5f * sqrtf((float)(LABEL_W * LABEL_W + LABEL_H * LABEL_H)) / LABEL_SCALE + 1.0f;
    int x0, y0, x1, y1;
    if (!clip_box(t, c.x - reach, c.y - reach, c.x + reach, c.y + reach, &x0, &y0, &x1, &y1)) {
        return;
    }
    /* Screen -> label bitmap: inverse of the frame rotation, scaled. */
    const float k = (float)LABEL_SCALE;
    const float ux = f->c * k, uy = -f->s * k;     /* d(bx)/dx, d(bx)/dy */
    const float vx = f->s * k, vy = f->c * k;      /* d(by)/dx, d(by)/dy */
    for (int y = y0; y < y1; ++y) {
        const float dy = (float)y + 0.5f - c.y;
        const float dx = (float)x0 + 0.5f - c.x;
        float bx = dx * ux + dy * uy + LABEL_W * 0.5f - 0.5f;
        float by = dx * vx + dy * vy + LABEL_H * 0.5f - 0.5f;
        for (int x = x0; x < x1; ++x, bx += ux, by += vx) {
            if (bx < 0.0f || by < 0.0f || bx >= LABEL_W - 1 || by >= LABEL_H - 1) {
                continue;
            }
            const int ix = (int)bx;
            const int iy = (int)by;
            const float fx = bx - (float)ix;
            const float fy = by - (float)iy;
            const float top = bmp[iy][ix] + (bmp[iy][ix + 1] - bmp[iy][ix]) * fx;
            const float bot = bmp[iy + 1][ix] + (bmp[iy + 1][ix + 1] - bmp[iy + 1][ix]) * fx;
            const float a = (top + (bot - top) * fy) * (1.0f / 255.0f);
            if (a > 0.004f && inside_clip((float)x + 0.5f, (float)y + 0.5f, clip_r)) {
                blend(t, x, y, color, a);
            }
        }
    }
}

static void draw_ladder(const target_t *t, const palette_t *pal, const frame_t *card_frame,
                        const card_t *card)
{
    const bool labels_cached = build_label_cache();
    char label[4];
    for (int deg = -LADDER_MAX_DEG; deg <= LADDER_MAX_DEG; deg += LADDER_STEP_DEG) {
        if (deg == 0) {
            continue;
        }
        const float v = card->pitch_px - (float)deg * PX_PER_DEG;
        /* Lines and labels outside the ladder window are never visible. */
        if (fabsf(v) > LADDER_CLIP_R + 24.0f) {
            continue;
        }
        const int mag = deg < 0 ? -deg : deg;
        const bool major = (mag % 10) == 0;
        /* Longer lines at larger angles, as on the reference instruments. */
        const int grow = mag < LADDER_GROW_DEG ? mag : LADDER_GROW_DEG;
        const float half = major ? 20.0f + 1.5f * (float)grow : 12.0f;
        const float thick = major ? 2.5f : 2.0f;
        const rgb_t color = deg > 0 ? pal->ladder_sky : pal->ladder_ground;
        fill_bar(t, card_frame, -half, v - thick * 0.5f, half, v + thick * 0.5f, color, LADDER_CLIP_R);
        if (major) {
            label[0] = (char)('0' + mag / 10);
            label[1] = '0';
            label[2] = '\0';
            const float off = half + 16.0f;
            if (labels_cached) {
                draw_label(t, card_frame, mag / 10, -off, v, color, LADDER_CLIP_R);
                draw_label(t, card_frame, mag / 10, off, v, color, LADDER_CLIP_R);
            } else {
                draw_text(t, card_frame, label, -off, v, DIGIT_H, DIGIT_STROKE, color, LADDER_CLIP_R);
                draw_text(t, card_frame, label, off, v, DIGIT_H, DIGIT_STROKE, color, LADDER_CLIP_R);
            }
        }
    }
}

static void draw_bank_scale(const target_t *t, const palette_t *pal)
{
    static const int ticks[] = { -60, -30, -20, -10, 10, 20, 30, 60 };
    for (size_t i = 0; i < sizeof(ticks) / sizeof(ticks[0]); ++i) {
        const int a = ticks[i];
        const bool big = (a % 30) == 0;
        const float w = big ? 4.0f : 3.0f;
        const frame_t f = make_frame(CX, CY, -(float)a);
        fill_bar(t, &f, -w * 0.5f, -FACE_R - 2.0f, w * 0.5f, big ? -170.0f : -184.0f,
                 pal->marks, FACE_CLIP);
    }
    /* Early-warning triangles at 45 degrees, before the 60-degree limit. */
    static const float warn[6] = { 0.0f, -182.0f, -8.0f, -198.0f, 8.0f, -198.0f };
    for (int side = -1; side <= 1; side += 2) {
        const frame_t f = make_frame(CX, CY, (float)(-45 * side));
        fill_triangle(t, &f, warn, pal->marks, FACE_CLIP);
    }
    static const float zero[6] = { 0.0f, -178.0f, -12.0f, -201.0f, 12.0f, -201.0f };
    const frame_t f0 = make_frame(CX, CY, 0.0f);
    fill_triangle(t, &f0, zero, pal->zero_index, FACE_CLIP);
}

static pt_t tube_point(float angle_rad, float radius)
{
    return (pt_t) { CX + radius * sinf(angle_rad), TUBE_CY + radius * cosf(angle_rad) };
}

/* The tube never moves: its coverage is computed once into a small mask. */
#define TUBE_BOX_X0     159
#define TUBE_BOX_Y0     380
#define TUBE_BOX_W      162
#define TUBE_BOX_H      46

typedef struct {
    bool built;
    uint8_t edge[TUBE_BOX_H][TUBE_BOX_W];   /* Outline+body coverage, 0..255. */
    uint8_t body[TUBE_BOX_H][TUBE_BOX_W];   /* Body share inside the outline. */
} tube_mask_t;

static tube_mask_t tube_mask;

static void build_tube_mask(void)
{
    if (tube_mask.built) {
        return;
    }
    const float end_s = TUBE_R * TUBE_HALF_DEG * DEG_TO_RAD;
    for (int j = 0; j < TUBE_BOX_H; ++j) {
        const float dy = (float)(TUBE_BOX_Y0 + j) + 0.5f - TUBE_CY;
        for (int i = 0; i < TUBE_BOX_W; ++i) {
            const float dx = (float)(TUBE_BOX_X0 + i) + 0.5f - CX;
            const float rho = sqrtf(dx * dx + dy * dy);
            const float s = fabsf(atan2f(dx, dy)) * TUBE_R;
            float d = fabsf(rho - TUBE_R);
            if (s > end_s) {
                const float e = s - end_s;
                d = sqrtf(e * e + d * d);
            }
            const float edge = clampf(TUBE_HALF_W + 1.0f - d + 0.5f, 0.0f, 1.0f);
            const float body = clampf(TUBE_HALF_W - 0.5f - d + 0.5f, 0.0f, 1.0f);
            tube_mask.edge[j][i] = (uint8_t)(edge * 255.0f + 0.5f);
            tube_mask.body[j][i] = (uint8_t)(body * 255.0f + 0.5f);
        }
    }
    tube_mask.built = true;
}

static void draw_tube(const target_t *t, const palette_t *pal)
{
    int x0, y0, x1, y1;
    if (clip_box(t, (float)TUBE_BOX_X0 + 1.0f, (float)TUBE_BOX_Y0 + 1.0f,
                 (float)(TUBE_BOX_X0 + TUBE_BOX_W) - 1.0f, (float)(TUBE_BOX_Y0 + TUBE_BOX_H) - 1.0f,
                 &x0, &y0, &x1, &y1)) {
        build_tube_mask();
        for (int y = y0; y < y1; ++y) {
            const int j = y - TUBE_BOX_Y0;
            for (int x = x0; x < x1; ++x) {
                const int i = x - TUBE_BOX_X0;
                const uint8_t edge = tube_mask.edge[j][i];
                if (edge == 0) {
                    continue;
                }
                const uint8_t body = tube_mask.body[j][i];
                const rgb_t c = body == 255 ? pal->tube
                                : (body == 0 ? pal->tube_line
                                   : mix(pal->tube_line, pal->tube, body / 255.0f));
                blend(t, x, y, c, edge / 255.0f);
            }
        }
    }
    const float wire = TUBE_WIRE_PX / TUBE_R;
    for (int side = -1; side <= 1; side += 2) {
        stroke_segment(t, tube_point(side * wire, TUBE_R - TUBE_HALF_W - 1.0f),
                       tube_point(side * wire, TUBE_R + TUBE_HALF_W + 1.0f), 2.0f,
                       pal->tube_line, NO_CLIP);
    }
}

static void draw_ball(const target_t *t, const palette_t *pal, float slip)
{
    fill_circle(t, tube_point(clampf(slip, -1.0f, 1.0f) * BALL_MAX_RAD, TUBE_R), BALL_R, pal->ball);
}

static void draw_flag(const target_t *t)
{
    const frame_t f = make_frame(70.0f, 270.0f, 18.0f);
    fill_bar(t, &f, 0.0f, 0.0f, 74.0f, 30.0f, flag_red, FACE_CLIP);
    draw_text(t, &f, "GYRO", 37.0f, 15.0f, 16.0f, 2.6f, flag_text, FACE_CLIP);
}

static void draw_aircraft(const target_t *t, const palette_t *pal)
{
    static const pt_t left[4] = { { 112, 236 }, { 206, 236 }, { 206, 246 }, { 118, 246 } };
    static const pt_t right[4] = { { 368, 236 }, { 362, 246 }, { 274, 246 }, { 274, 236 } };
    static const pt_t arm_l[4] = { { 206, 236 }, { 240, 262 }, { 240, 272 }, { 206, 246 } };
    static const pt_t arm_r[4] = { { 240, 262 }, { 274, 236 }, { 274, 246 }, { 240, 272 } };
    fill_convex(t, left, 4, pal->aircraft, NO_CLIP);
    fill_convex(t, right, 4, pal->aircraft, NO_CLIP);
    fill_convex(t, arm_l, 4, pal->aircraft, NO_CLIP);
    fill_convex(t, arm_r, 4, pal->aircraft, NO_CLIP);
    fill_circle(t, (pt_t) { CX, 241.0f }, 6.0f, pal->aircraft);
}

static void draw_screws(const target_t *t, const palette_t *pal)
{
    static const float pos[2] = { SCREW_INSET, ATTITUDE_SCREEN_SIZE - SCREW_INSET };
    for (int i = 0; i < 4; ++i) {
        const pt_t c = { pos[i & 1], pos[i >> 1] };
        fill_circle(t, c, SCREW_R, pal->screw);
        stroke_segment(t, (pt_t) { c.x - 6.0f, c.y - 6.0f }, (pt_t) { c.x + 6.0f, c.y + 6.0f },
                       2.5f, pal->panel, NO_CLIP);
    }
}

/* Static overlays (bank scale, tube, aircraft, screws) never move: render them
 * once per theme into a colour+coverage layer and composite it each frame.
 * Built and read on the render task only. */
typedef struct {
    uint16_t *color;
    uint8_t *alpha;
    int16_t row_lo[ATTITUDE_SCREEN_SIZE];
    int16_t row_hi[ATTITUDE_SCREEN_SIZE];   /* Exclusive; lo >= hi means empty. */
    bool failed;
} overlay_t;

static overlay_t overlays[ATTITUDE_THEME_COUNT];

static void draw_static_overlays(const target_t *t, const palette_t *pal)
{
    draw_bank_scale(t, pal);
    draw_tube(t, pal);
    draw_aircraft(t, pal);
    draw_screws(t, pal);
}

static const overlay_t *overlay_get(const palette_t *pal)
{
    const size_t theme = (size_t)(pal - palettes);
    overlay_t *o = &overlays[theme];
    if (o->color || o->failed) {
        return o->color ? o : NULL;
    }
    const size_t n = (size_t)ATTITUDE_SCREEN_SIZE * ATTITUDE_SCREEN_SIZE;
    uint16_t *color = calloc(n, sizeof(uint16_t));
    uint8_t *alpha = calloc(n, sizeof(uint8_t));
    if (!color || !alpha) {
        free(color);
        free(alpha);
        o->failed = true;
        return NULL;
    }
    const target_t layer = {
        .pixels = (uint8_t *)color,
        .stride = ATTITUDE_SCREEN_SIZE * sizeof(uint16_t),
        .x0 = 0, .y0 = 0, .x1 = ATTITUDE_SCREEN_SIZE, .y1 = ATTITUDE_SCREEN_SIZE,
        .alpha = alpha,
    };
    draw_static_overlays(&layer, pal);
    for (int y = 0; y < ATTITUDE_SCREEN_SIZE; ++y) {
        const uint8_t *row = alpha + (size_t)y * ATTITUDE_SCREEN_SIZE;
        int lo = 0;
        int hi = ATTITUDE_SCREEN_SIZE;
        while (lo < hi && row[lo] == 0) {
            ++lo;
        }
        while (hi > lo && row[hi - 1] == 0) {
            --hi;
        }
        o->row_lo[y] = (int16_t)lo;
        o->row_hi[y] = (int16_t)hi;
    }
    o->color = color;
    o->alpha = alpha;
    return o;
}

static void composite_overlay(const target_t *t, const overlay_t *o)
{
    for (int y = t->y0; y < t->y1; ++y) {
        const int lo = o->row_lo[y] > t->x0 ? o->row_lo[y] : t->x0;
        const int hi = o->row_hi[y] < t->x1 ? o->row_hi[y] : t->x1;
        if (lo >= hi) {
            continue;
        }
        const size_t base = (size_t)y * ATTITUDE_SCREEN_SIZE;
        uint16_t *p = (uint16_t *)(void *)pixel_at(t, lo, y);
        for (int x = lo; x < hi; ++x, ++p) {
            const uint8_t a = o->alpha[base + x];
            if (a == 255) {
                *p = o->color[base + x];
            } else if (a != 0) {
                *p = blend565(*p, o->color[base + x], (a * 257) >> 8);
            }
        }
    }
}

void attitude_render(const attitude_view_t *view, const esp_gsp_canvas_surface_t *surface)
{
    const target_t t = {
        .pixels = surface->pixels,
        .stride = surface->stride_bytes,
        .x0 = surface->x,
        .y0 = surface->y,
        .x1 = surface->x + surface->width,
        .y1 = surface->y + surface->height,
        .rgb888 = surface->pixel_format == ESP_GSP_CANVAS_PIXEL_RGB888,
    };
    const unsigned theme = view->theme < ATTITUDE_THEME_COUNT ? view->theme : 0;
    const palette_t *pal = &palettes[theme];
    /* The card turns counter-clockwise in a right bank and drops when nose up. */
    const frame_t card_frame = make_frame(CX, CY, view->roll_deg);
    const card_t card = {
        .s = card_frame.s,
        .c = card_frame.c,
        .pitch_px = view->pitch_deg * PX_PER_DEG,
    };
    PROF_MARK(0);
    draw_base(&t, pal, &card);
    PROF_MARK(1);
    draw_ladder(&t, pal, &card_frame, &card);
    PROF_MARK(2);
    static const float pointer[6] = { 0.0f, -186.0f, -11.0f, -166.0f, 11.0f, -166.0f };
    fill_triangle(&t, &card_frame, pointer, pal->sky_pointer, FACE_CLIP);
    PROF_MARK(3);
    const overlay_t *overlay = t.rgb888 ? NULL : overlay_get(pal);
    if (overlay) {
        composite_overlay(&t, overlay);
    } else {
        draw_static_overlays(&t, pal);
    }
    PROF_MARK(4);
    draw_ball(&t, pal, view->slip);
    if (view->gyro_flag) {
        draw_flag(&t);
    }
    PROF_MARK(5);
}

void attitude_render_profile_take(uint32_t out_us[ATTITUDE_RENDER_PROFILE_N])
{
    for (int i = 0; i < ATTITUDE_RENDER_PROFILE_N; ++i) {
        out_us[i] = (uint32_t)prof_acc_us[i];
        prof_acc_us[i] = 0;
    }
}
