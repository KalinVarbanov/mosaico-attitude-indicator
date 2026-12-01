// SPDX-License-Identifier: Apache-2.0
#include "attitude_draw.h"

#include <stdlib.h>

/* ---------- Clipping ------------------------------------------------------ */

bool clip_box(const target_t *t, float minx, float miny, float maxx, float maxy,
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

/* ---------- Anti-aliased primitives --------------------------------------- */

void fill_convex(const target_t *t, const pt_t *p, int n, rgb_t color, float clip_r)
{
    if (n < 3 || n > 8) {
        return;
    }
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
    if (!clip_box(t, minx, miny, maxx, maxy, &x0, &y0, &x1, &y1)) {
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

void stroke_segment(const target_t *t, pt_t a, pt_t b, float width, rgb_t color, float clip_r)
{
    stroke_segment_a(t, a, b, width, color, 1.0f, clip_r);
}

void stroke_segment_a(const target_t *t, pt_t a, pt_t b, float width, rgb_t color, float alpha,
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
    const float out2 = r >= 0.5f ? (r + 0.5f) * (r + 0.5f) : 1.0f;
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
            float cov;
            if (d2 <= in2) {
                cov = 1.0f;
            } else if (r >= 0.5f) {
                cov = clampf(r - sqrtf(d2) + 0.5f, 0.0f, 1.0f);
            } else {
                /* Hairlines keep their weight as partial coverage. */
                cov = clampf(1.0f - sqrtf(d2), 0.0f, 1.0f) * 2.0f * r;
            }
            if (cov > 0.0f && inside_clip(px, py, clip_r)) {
                blend(t, x, y, color, cov * alpha);
            }
        }
    }
}

void fill_circle(const target_t *t, pt_t c, float radius, rgb_t color, float alpha)
{
    int x0, y0, x1, y1;
    if (!clip_box(t, c.x - radius, c.y - radius, c.x + radius, c.y + radius, &x0, &y0, &x1, &y1)) {
        return;
    }
    const float in2 = radius > 0.5f ? (radius - 0.5f) * (radius - 0.5f) : -1.0f;
    const float out2 = (radius + 0.5f) * (radius + 0.5f);
    for (int y = y0; y < y1; ++y) {
        const float dy = (float)y + 0.5f - c.y;
        for (int x = x0; x < x1; ++x) {
            const float dx = (float)x + 0.5f - c.x;
            const float d2 = dx * dx + dy * dy;
            if (d2 >= out2) {
                continue;
            }
            const float cov = d2 <= in2 ? 1.0f : clampf(radius - sqrtf(d2) + 0.5f, 0.0f, 1.0f);
            blend(t, x, y, color, cov * alpha);
        }
    }
}

void stroke_circle(const target_t *t, pt_t c, float radius, float width, rgb_t color)
{
    const float reach = radius + width;
    int x0, y0, x1, y1;
    if (!clip_box(t, c.x - reach, c.y - reach, c.x + reach, c.y + reach, &x0, &y0, &x1, &y1)) {
        return;
    }
    const float hw = width * 0.5f;
    for (int y = y0; y < y1; ++y) {
        const float dy = (float)y + 0.5f - c.y;
        for (int x = x0; x < x1; ++x) {
            const float dx = (float)x + 0.5f - c.x;
            const float d = fabsf(sqrtf(dx * dx + dy * dy) - radius);
            if (d < hw + 0.5f) {
                blend(t, x, y, color, clampf(hw - d + 0.5f, 0.0f, 1.0f));
            }
        }
    }
}

/* Arc in screen degrees (0 = right, 90 = down), drawn as short segments. */
void stroke_arc(const target_t *t, pt_t c, float radius, float deg0, float deg1, float width,
                rgb_t color, float clip_r)
{
    const int steps = (int)(fabsf(deg1 - deg0) / 3.0f) + 1;
    pt_t prev = { c.x + radius * cosf(deg0 * DEG_TO_RAD), c.y + radius * sinf(deg0 * DEG_TO_RAD) };
    for (int i = 1; i <= steps; ++i) {
        const float a = (deg0 + (deg1 - deg0) * (float)i / (float)steps) * DEG_TO_RAD;
        const pt_t next = { c.x + radius * cosf(a), c.y + radius * sinf(a) };
        stroke_segment(t, prev, next, width, color, clip_r);
        prev = next;
    }
}

void fill_bar(const target_t *t, const frame_t *f, float u0, float v0, float u1, float v1,
              rgb_t color, float clip_r)
{
    const pt_t q[4] = {
        to_screen(f, u0, v0), to_screen(f, u1, v0), to_screen(f, u1, v1), to_screen(f, u0, v1),
    };
    fill_convex(t, q, 4, color, clip_r);
}

void fill_poly_frame(const target_t *t, const frame_t *f, const float *uv, int n, rgb_t color,
                     float clip_r)
{
    pt_t q[8];
    if (n > 8) {
        n = 8;
    }
    for (int i = 0; i < n; ++i) {
        q[i] = to_screen(f, uv[2 * i], uv[2 * i + 1]);
    }
    fill_convex(t, q, n, color, clip_r);
}

void fill_rrect(const target_t *t, float x0, float y0, float x1, float y1, float r, rgb_t color,
                float alpha)
{
    int bx0, by0, bx1, by1;
    if (!clip_box(t, x0, y0, x1, y1, &bx0, &by0, &bx1, &by1)) {
        return;
    }
    for (int y = by0; y < by1; ++y) {
        const float py = (float)y + 0.5f;
        for (int x = bx0; x < bx1; ++x) {
            const float d = sd_rrect((float)x + 0.5f, py, x0, y0, x1, y1, r);
            if (d < 0.5f) {
                blend(t, x, y, color, clampf(0.5f - d, 0.0f, 1.0f) * alpha);
            }
        }
    }
}

void stroke_rrect(const target_t *t, float x0, float y0, float x1, float y1, float r, float width,
                  rgb_t color)
{
    const float hw = width * 0.5f;
    int bx0, by0, bx1, by1;
    if (!clip_box(t, x0 - hw, y0 - hw, x1 + hw, y1 + hw, &bx0, &by0, &bx1, &by1)) {
        return;
    }
    for (int y = by0; y < by1; ++y) {
        const float py = (float)y + 0.5f;
        for (int x = bx0; x < bx1; ++x) {
            const float d = fabsf(sd_rrect((float)x + 0.5f, py, x0, y0, x1, y1, r));
            if (d < hw + 0.5f) {
                blend(t, x, y, color, clampf(hw - d + 0.5f, 0.0f, 1.0f));
            }
        }
    }
}

/* ---------- Stencil font: strokes in a 0.6 x 1.0 glyph box, y down --------- */

#define GLYPH_MAX_SEGS  1100
#define GLYPH_GAP       0.22f
#define GLYPH_DEGREE    '^'
#define GLYPH_BE        1       /* Cyrillic Б */
#define GLYPH_I         2       /* Cyrillic И */
#define GLYPH_PE        3       /* Cyrillic П */
#define GLYPH_EL        4       /* Cyrillic Л */

/* Glyph strokes are generated once and cached as unit-box segments.
 * Only the render task touches the cache. */
typedef struct {
    bool built;
    uint16_t start[128];
    uint8_t count[128];
    uint16_t used;
    float seg[GLYPH_MAX_SEGS][4];
} glyph_cache_t;

static glyph_cache_t glyph_cache;
static unsigned char pen_ch;

static void pen_line(float ax, float ay, float bx, float by)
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
    ++g->count[pen_ch];
}

static void pen_poly(const float *p, int n)
{
    for (int i = 0; i + 1 < n; ++i) {
        pen_line(p[2 * i], p[2 * i + 1], p[2 * i + 2], p[2 * i + 3]);
    }
}

/* Elliptic arc from deg0 to deg1 (0 = right, 90 = down). */
static void pen_arc(float cx, float cy, float rx, float ry, float deg0, float deg1, int steps)
{
    float px = cx + rx * cosf(deg0 * DEG_TO_RAD);
    float py = cy + ry * sinf(deg0 * DEG_TO_RAD);
    for (int i = 1; i <= steps; ++i) {
        const float a = (deg0 + (deg1 - deg0) * (float)i / (float)steps) * DEG_TO_RAD;
        const float nx = cx + rx * cosf(a);
        const float ny = cy + ry * sinf(a);
        pen_line(px, py, nx, ny);
        px = nx;
        py = ny;
    }
}

#define POLY(...) do { static const float p_[] = { __VA_ARGS__ }; \
        pen_poly(p_, (int)(sizeof(p_) / sizeof(p_[0]) / 2)); } while (0)

static void pen_glyph(int ch)
{
    switch (ch) {
    case '0': pen_arc(0.30f, 0.50f, 0.27f, 0.48f, 0.0f, 360.0f, 18); break;
    case '1': POLY(0.12f, 0.17f, 0.34f, 0.0f, 0.34f, 1.0f); break;
    case '2':
        pen_arc(0.30f, 0.28f, 0.26f, 0.26f, 180.0f, 390.0f, 10);
        POLY(0.525f, 0.41f, 0.04f, 1.0f, 0.58f, 1.0f);
        break;
    case '3':
        pen_arc(0.30f, 0.26f, 0.24f, 0.24f, 200.0f, 450.0f, 10);
        pen_arc(0.30f, 0.74f, 0.27f, 0.26f, 270.0f, 520.0f, 10);
        break;
    case '4': POLY(0.44f, 1.0f, 0.44f, 0.0f, 0.02f, 0.68f, 0.60f, 0.68f); break;
    case '5':
        POLY(0.55f, 0.0f, 0.10f, 0.0f, 0.07f, 0.44f);
        pen_arc(0.30f, 0.68f, 0.27f, 0.30f, 235.0f, 520.0f, 12);
        break;
    case '6':
        pen_arc(0.30f, 0.70f, 0.27f, 0.29f, 0.0f, 360.0f, 14);
        POLY(0.04f, 0.66f, 0.42f, 0.0f);
        break;
    case '7': POLY(0.02f, 0.0f, 0.58f, 0.0f, 0.20f, 1.0f); break;
    case '8':
        pen_arc(0.30f, 0.25f, 0.22f, 0.24f, 0.0f, 360.0f, 12);
        pen_arc(0.30f, 0.73f, 0.27f, 0.27f, 0.0f, 360.0f, 14);
        break;
    case '9':
        pen_arc(0.30f, 0.30f, 0.27f, 0.29f, 0.0f, 360.0f, 14);
        POLY(0.56f, 0.34f, 0.18f, 1.0f);
        break;
    case 'A': POLY(0.02f, 1.0f, 0.30f, 0.0f, 0.58f, 1.0f); POLY(0.12f, 0.64f, 0.48f, 0.64f); break;
    case 'B':
        POLY(0.34f, 0.47f, 0.06f, 0.47f, 0.06f, 0.0f, 0.32f, 0.0f);
        pen_arc(0.32f, 0.235f, 0.22f, 0.235f, 270.0f, 450.0f, 8);
        POLY(0.06f, 0.47f, 0.06f, 1.0f, 0.34f, 1.0f);
        pen_arc(0.34f, 0.735f, 0.24f, 0.265f, 270.0f, 450.0f, 8);
        break;
    case 'C': pen_arc(0.32f, 0.50f, 0.28f, 0.48f, 40.0f, 320.0f, 16); break;
    case 'D':
        POLY(0.26f, 0.0f, 0.06f, 0.0f, 0.06f, 1.0f, 0.26f, 1.0f);
        pen_arc(0.26f, 0.50f, 0.30f, 0.50f, 270.0f, 450.0f, 12);
        break;
    case 'E': POLY(0.56f, 0.0f, 0.06f, 0.0f, 0.06f, 1.0f, 0.56f, 1.0f); POLY(0.06f, 0.5f, 0.46f, 0.5f); break;
    case 'F': POLY(0.56f, 0.0f, 0.06f, 0.0f, 0.06f, 1.0f); POLY(0.06f, 0.5f, 0.44f, 0.5f); break;
    case 'G':
        pen_arc(0.31f, 0.50f, 0.28f, 0.48f, 320.0f, 30.0f, 16);
        POLY(0.34f, 0.57f, 0.59f, 0.57f, 0.59f, 0.84f);
        break;
    case 'H': POLY(0.06f, 0.0f, 0.06f, 1.0f); POLY(0.54f, 0.0f, 0.54f, 1.0f); POLY(0.06f, 0.5f, 0.54f, 0.5f); break;
    case 'I': POLY(0.30f, 0.0f, 0.30f, 1.0f); POLY(0.14f, 0.0f, 0.46f, 0.0f); POLY(0.14f, 1.0f, 0.46f, 1.0f); break;
    case 'J': POLY(0.50f, 0.0f, 0.50f, 0.72f); pen_arc(0.29f, 0.72f, 0.21f, 0.28f, 0.0f, 180.0f, 8); break;
    case 'K': POLY(0.06f, 0.0f, 0.06f, 1.0f); POLY(0.56f, 0.0f, 0.06f, 0.62f); POLY(0.24f, 0.40f, 0.58f, 1.0f); break;
    case 'L': POLY(0.06f, 0.0f, 0.06f, 1.0f, 0.54f, 1.0f); break;
    case 'M': POLY(0.04f, 1.0f, 0.04f, 0.0f, 0.30f, 0.62f, 0.56f, 0.0f, 0.56f, 1.0f); break;
    case 'N': POLY(0.06f, 1.0f, 0.06f, 0.0f, 0.54f, 1.0f, 0.54f, 0.0f); break;
    case 'O': pen_arc(0.30f, 0.50f, 0.29f, 0.48f, 0.0f, 360.0f, 20); break;
    case 'P':
        POLY(0.06f, 1.0f, 0.06f, 0.0f, 0.34f, 0.0f);
        pen_arc(0.34f, 0.26f, 0.24f, 0.26f, 270.0f, 450.0f, 8);
        POLY(0.34f, 0.52f, 0.06f, 0.52f);
        break;
    case 'Q':
        pen_arc(0.30f, 0.50f, 0.29f, 0.48f, 0.0f, 360.0f, 20);
        POLY(0.36f, 0.70f, 0.60f, 1.02f);
        break;
    case 'R':
        POLY(0.06f, 1.0f, 0.06f, 0.0f, 0.34f, 0.0f);
        pen_arc(0.34f, 0.25f, 0.24f, 0.25f, 270.0f, 450.0f, 8);
        POLY(0.34f, 0.50f, 0.06f, 0.50f);
        POLY(0.30f, 0.50f, 0.58f, 1.0f);
        break;
    case 'S':
        pen_arc(0.30f, 0.26f, 0.25f, 0.25f, 330.0f, 90.0f, 12);
        pen_arc(0.30f, 0.74f, 0.27f, 0.26f, 270.0f, 510.0f, 12);
        break;
    case 'T': POLY(0.02f, 0.0f, 0.58f, 0.0f); POLY(0.30f, 0.0f, 0.30f, 1.0f); break;
    case 'U':
        POLY(0.06f, 0.0f, 0.06f, 0.70f);
        pen_arc(0.30f, 0.70f, 0.24f, 0.30f, 180.0f, 0.0f, 10);
        POLY(0.54f, 0.70f, 0.54f, 0.0f);
        break;
    case 'V': POLY(0.02f, 0.0f, 0.30f, 1.0f, 0.58f, 0.0f); break;
    case 'W': POLY(0.0f, 0.0f, 0.14f, 1.0f, 0.30f, 0.35f, 0.46f, 1.0f, 0.60f, 0.0f); break;
    case 'X': POLY(0.04f, 0.0f, 0.56f, 1.0f); POLY(0.56f, 0.0f, 0.04f, 1.0f); break;
    case 'Y': POLY(0.02f, 0.0f, 0.30f, 0.48f, 0.58f, 0.0f); POLY(0.30f, 0.48f, 0.30f, 1.0f); break;
    case 'Z': POLY(0.04f, 0.0f, 0.56f, 0.0f, 0.04f, 1.0f, 0.56f, 1.0f); break;
    case '.': POLY(0.10f, 0.97f, 0.12f, 0.97f); break;
    case ':': POLY(0.10f, 0.30f, 0.12f, 0.30f); POLY(0.10f, 0.97f, 0.12f, 0.97f); break;
    case '-': POLY(0.10f, 0.52f, 0.50f, 0.52f); break;
    case '+': POLY(0.08f, 0.52f, 0.52f, 0.52f); POLY(0.30f, 0.30f, 0.30f, 0.74f); break;
    case '/': POLY(0.52f, 0.0f, 0.08f, 1.0f); break;
    case GLYPH_DEGREE: pen_arc(0.17f, 0.15f, 0.12f, 0.13f, 0.0f, 360.0f, 10); break;
    case GLYPH_BE:
        POLY(0.54f, 0.0f, 0.06f, 0.0f, 0.06f, 1.0f, 0.34f, 1.0f);
        pen_arc(0.34f, 0.73f, 0.24f, 0.27f, 90.0f, -90.0f, 8);
        POLY(0.34f, 0.46f, 0.06f, 0.46f);
        break;
    case GLYPH_I: POLY(0.06f, 0.0f, 0.06f, 1.0f, 0.54f, 0.0f, 0.54f, 1.0f); break;
    case GLYPH_PE: POLY(0.06f, 1.0f, 0.06f, 0.0f, 0.54f, 0.0f, 0.54f, 1.0f); break;
    case GLYPH_EL: POLY(0.02f, 1.0f, 0.18f, 0.0f, 0.54f, 0.0f, 0.54f, 1.0f); break;
    default: break;
    }
}

static void build_glyph_cache(void)
{
    glyph_cache_t *g = &glyph_cache;
    if (g->built) {
        return;
    }
    for (int ch = 1; ch < 128; ++ch) {
        pen_ch = (unsigned char)ch;
        g->start[ch] = g->used;
        g->count[ch] = 0;
        pen_glyph(ch);
    }
    g->built = true;
}

/* Next glyph code from UTF-8 text; 0 at the end. */
static int next_glyph(const char **text)
{
    const unsigned char *s = (const unsigned char *)*text;
    if (s[0] == 0) {
        return 0;
    }
    if (s[0] < 0x80) {
        *text += 1;
        return s[0] >= 'a' && s[0] <= 'z' ? s[0] - 32 : s[0];
    }
    if (s[0] == 0xC2 && s[1] == 0xB0) {
        *text += 2;
        return GLYPH_DEGREE;
    }
    if (s[0] == 0xD0 && s[1] >= 0x80) {
        *text += 2;
        switch (0x400 | (s[1] & 0x3f)) {
        case 0x410: return 'A';
        case 0x411: return GLYPH_BE;
        case 0x412: return 'B';
        case 0x415: return 'E';
        case 0x418: return GLYPH_I;
        case 0x41A: return 'K';
        case 0x41B: return GLYPH_EL;
        case 0x41C: return 'M';
        case 0x41D: return 'H';
        case 0x41E: return 'O';
        case 0x41F: return GLYPH_PE;
        case 0x420: return 'P';
        case 0x421: return 'C';
        case 0x422: return 'T';
        case 0x425: return 'X';
        default: return ' ';
        }
    }
    /* Skip any other multi-byte sequence. */
    int n = 1;
    while ((s[n] & 0xC0) == 0x80) {
        ++n;
    }
    *text += n;
    return ' ';
}

static float glyph_advance(int ch)
{
    switch (ch) {
    case '.':
    case ':':
        return 0.24f;
    case GLYPH_DEGREE:
        return 0.36f;
    case ' ':
        return 0.42f;
    case '1':
        return 0.50f;
    default:
        return 0.60f;
    }
}

float text_width(const char *text, const font_t *font)
{
    float w = 0.0f;
    int n = 0;
    int ch;
    while ((ch = next_glyph(&text)) != 0) {
        w += glyph_advance(ch);
        ++n;
    }
    if (n == 0) {
        return 0.0f;
    }
    return (w + (float)(n - 1) * GLYPH_GAP) * font->h * font->aspect;
}

void draw_text(const target_t *t, const frame_t *f, const char *text, float cu, float cv,
               const font_t *font, rgb_t color, float clip_r)
{
    const float total = text_width(text, font);
    if (total <= 0.0f) {
        return;
    }
    const float h = font->h;
    /* Cull the whole label against the region and the clip circle first. */
    const pt_t centre = to_screen(f, cu, cv);
    const float reach = total * 0.5f + h + font->stroke;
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
    const float sx = h * font->aspect;
    float u0 = cu - total * 0.5f;
    const float v0 = cv - h * 0.5f;
    int ch;
    while ((ch = next_glyph(&text)) != 0) {
        const float (*seg)[4] = &glyph_cache.seg[glyph_cache.start[ch]];
        for (unsigned k = 0; k < glyph_cache.count[ch]; ++k) {
            stroke_segment(t, to_screen(f, u0 + seg[k][0] * sx, v0 + seg[k][1] * h),
                           to_screen(f, u0 + seg[k][2] * sx, v0 + seg[k][3] * h),
                           font->stroke, color, clip_r);
        }
        u0 += (glyph_advance(ch) + GLYPH_GAP) * sx;
    }
}

void draw_label(const target_t *t, const char *text, float x, float y, int align,
                const font_t *font, rgb_t color)
{
    const float w = text_width(text, font);
    const frame_t f = make_frame(0.0f, 0.0f, 0.0f);
    const float cx = align < 0 ? x + w * 0.5f : (align > 0 ? x - w * 0.5f : x);
    draw_text(t, &f, text, cx, y, font, color, NO_CLIP);
}

/* ---------- Text sprites ---------------------------------------------------- */

#define SPRITE_SCALE 2

bool sprite_build(sprite_t *sprite, const char *text, const font_t *font)
{
    sprite_free(sprite);
    const font_t big = { font->h * SPRITE_SCALE, font->stroke * SPRITE_SCALE, font->aspect };
    const int w = (int)ceilf(text_width(text, &big) + big.stroke) + 6;
    const int h = (int)ceilf(big.h + big.stroke) + 6;
    uint8_t *a = calloc((size_t)w * (size_t)h, 1);
    uint16_t *scratch = malloc((size_t)w * (size_t)h * sizeof(uint16_t));
    if (!a || !scratch) {
        free(a);
        free(scratch);
        return false;
    }
    const target_t layer = {
        .pixels = (uint8_t *)scratch,
        .stride = (size_t)w * sizeof(uint16_t),
        .x0 = 0, .y0 = 0, .x1 = w, .y1 = h,
        .alpha = a,
    };
    const frame_t f = make_frame((float)w * 0.5f, (float)h * 0.5f, 0.0f);
    const rgb_t white = { 255, 255, 255 };
    draw_text(&layer, &f, text, 0.0f, 0.0f, &big, white, NO_CLIP);
    free(scratch);
    sprite->w = w;
    sprite->h = h;
    sprite->a = a;
    return true;
}

void sprite_free(sprite_t *sprite)
{
    free(sprite->a);
    sprite->a = NULL;
    sprite->w = sprite->h = 0;
}

void draw_sprite(const target_t *t, const frame_t *f, const sprite_t *sprite, float cu, float cv,
                 rgb_t color, float clip_r)
{
    if (!sprite->a) {
        return;
    }
    const int bw = sprite->w;
    const int bh = sprite->h;
    const pt_t c = to_screen(f, cu, cv);
    const float reach = 0.5f * sqrtf((float)(bw * bw + bh * bh)) / SPRITE_SCALE + 1.0f;
    if (clip_r > 0.0f) {
        const float dx = c.x - CX;
        const float dy = c.y - CY;
        if (dx * dx + dy * dy > (clip_r + reach) * (clip_r + reach)) {
            return;
        }
    }
    int x0, y0, x1, y1;
    if (!clip_box(t, c.x - reach, c.y - reach, c.x + reach, c.y + reach, &x0, &y0, &x1, &y1)) {
        return;
    }
    /* Screen -> sprite bitmap: inverse of the frame rotation, scaled. */
    const float k = (float)SPRITE_SCALE;
    const float ux = f->c * k, uy = -f->s * k;     /* d(bx)/dx, d(bx)/dy */
    const float vx = f->s * k, vy = f->c * k;      /* d(by)/dx, d(by)/dy */
    const float maxx = (float)(bw - 1);
    const float maxy = (float)(bh - 1);
    for (int y = y0; y < y1; ++y) {
        const float dy = (float)y + 0.5f - c.y;
        const float dx = (float)x0 + 0.5f - c.x;
        float bx = dx * ux + dy * uy + (float)bw * 0.5f - 0.5f;
        float by = dx * vx + dy * vy + (float)bh * 0.5f - 0.5f;
        for (int x = x0; x < x1; ++x, bx += ux, by += vx) {
            if (bx < 0.0f || by < 0.0f || bx >= maxx || by >= maxy) {
                continue;
            }
            const int ix = (int)bx;
            const int iy = (int)by;
            const uint8_t *r0 = sprite->a + (size_t)iy * (size_t)bw + (size_t)ix;
            const uint8_t *r1 = r0 + bw;
            if ((r0[0] | r0[1] | r1[0] | r1[1]) == 0) {
                continue;
            }
            const float fx = bx - (float)ix;
            const float fy = by - (float)iy;
            const float top = r0[0] + (r0[1] - r0[0]) * fx;
            const float bot = r1[0] + (r1[1] - r1[0]) * fx;
            const float a = (top + (bot - top) * fy) * (1.0f / 255.0f);
            if (a > 0.004f && inside_clip((float)x + 0.5f, (float)y + 0.5f, clip_r)) {
                blend(t, x, y, color, a);
            }
        }
    }
}

/* ---------- Value noise --------------------------------------------------- */

float value_noise(float x, float y, uint32_t seed)
{
    const float fx0 = floorf(x);
    const float fy0 = floorf(y);
    const int ix = (int)fx0;
    const int iy = (int)fy0;
    float fx = x - fx0;
    float fy = y - fy0;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    const float a = hash01(ix, iy, seed);
    const float b = hash01(ix + 1, iy, seed);
    const float c = hash01(ix, iy + 1, seed);
    const float d = hash01(ix + 1, iy + 1, seed);
    const float top = a + (b - a) * fx;
    const float bot = c + (d - c) * fx;
    return top + (bot - top) * fy;
}

float fbm(float x, float y, float base, int octaves, uint32_t seed)
{
    float freq = 1.0f / base;
    float amp = 1.0f;
    float sum = 0.0f;
    float total = 0.0f;
    for (int o = 0; o < octaves; ++o) {
        sum += value_noise(x * freq, y * freq, seed + (uint32_t)o * 101u) * amp;
        total += amp;
        freq *= 2.0f;
        amp *= 0.5f;
    }
    return sum / total;
}
