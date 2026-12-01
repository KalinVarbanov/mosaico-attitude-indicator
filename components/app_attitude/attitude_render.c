// SPDX-License-Identifier: Apache-2.0
#include "attitude_render.h"

#include <stdio.h>
#include <stdlib.h>

#include "attitude_draw.h"
#include "attitude_style.h"

/* Per-layer render time (device only), read by app_attitude's perf log. */
static int64_t prof_acc_us[ATTITUDE_RENDER_PROFILE_N];
#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "esp_timer.h"
#define BUILD_NOW() esp_timer_get_time()
#define PROF_MARK(i) do { \
        const int64_t now_ = esp_timer_get_time(); \
        if ((i) > 0) { prof_acc_us[(i) - 1] += now_ - prof_last_us; } \
        prof_last_us = now_; \
    } while (0)
static int64_t prof_last_us;
#else
#define PROF_MARK(i) do { } while (0)
#define BUILD_NOW() 0
#endif

/* Geometry in native 480x480 pixels. */
#define FACE_R          200.0f
#define PX_PER_DEG      5.0f
#define LADDER_GROW_DEG 30      /* Classic lines stop widening beyond this angle. */
#define FACE_CLIP       FACE_R
#define LADDER_CLIP_R   136.0f
#define PFD_CLIP_R      170.0f
#define HUD_CLIP_R      198.0f
#define RIM_W           11.0f   /* Width of the rim shading band. */

/* Inclinometer tube: an arc whose centre of curvature lies above the face. */
#define TUBE_CY         152.0f
#define TUBE_R          260.0f
#define TUBE_HALF_W     11.0f
#define TUBE_HALF_DEG   15.0f
#define TUBE_WIRE_PX    12.0f
#define BALL_R          9.0f
#define BALL_MAX_RAD    0.20f

/* EFIS attitude window. */
#define RECT_X0         40.0f
#define RECT_Y0         40.0f
#define RECT_X1         440.0f
#define RECT_Y1         428.0f
#define RECT_R          18.0f
#define READOUT_Y       450.0f

/* Setup control positions. */
#define KNOB_X          414.0f
#define KNOB_Y          414.0f
#define GLASS_MENU_X    240.0f
#define GLASS_MENU_Y    452.0f

/* Everything that moves stays within the face plus its anti-aliased edge. */
#define DIRTY_R         (FACE_R + 2.0f)

static const rgb_t black = RGB(0x000000);
static const rgb_t white = RGB(0xffffff);
static const rgb_t flag_red = RGB(0xc8102e);

/* ---------- Dirty regions ------------------------------------------------- */

static size_t circle_bands(gsp_rect_t *out, size_t max)
{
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
        if (x1 > SCREEN) {
            x1 = SCREEN;
        }
        out[n++] = (gsp_rect_t) { x0, y0, x1, y1 };
    }
    return n;
}

size_t attitude_render_dirty_bands(const attitude_view_t *view, gsp_rect_t *out, size_t max)
{
    if (!view || !out || max == 0) {
        return 0;
    }
    if (style_get(view->style)->face != FACE_RECT) {
        return circle_bands(out, max);
    }
    /* Attitude window in bands, plus the readout strip. */
    const int x0 = (int)RECT_X0 & ~3;
    const int x1 = ((int)RECT_X1 + 3) & ~3;
    if (max == 1) {
        out[0] = (gsp_rect_t) { x0, (int)RECT_Y0, x1, (int)READOUT_Y + 18 };
        return 1;
    }
    const size_t window_bands = max - 1;
    const int top = (int)RECT_Y0;
    const int height = (int)RECT_Y1 - top;
    size_t n = 0;
    for (size_t i = 0; i < window_bands; ++i) {
        const int y0 = top + (int)((long)height * (long)i / (long)window_bands);
        const int y1 = top + (int)((long)height * (long)(i + 1) / (long)window_bands);
        if (y1 > y0) {
            out[n++] = (gsp_rect_t) { x0, y0, x1, y1 };
        }
    }
    out[n++] = (gsp_rect_t) { x0, (int)RECT_Y1, x1, (int)READOUT_Y + 18 };
    return n;
}

/* ---------- Touch targets ------------------------------------------------- */

attitude_hit_t attitude_render_hit(const attitude_view_t *view, int x, int y)
{
    if (!view) {
        return ATTITUDE_HIT_NONE;
    }
    if (view->settings) {
        return settings_hit(view, x, y);
    }
    const style_t *st = style_get(view->style);
    const float px = (float)x;
    const float py = (float)y;
    bool menu;
    if (st->face == FACE_RECT) {
        const float dx = px - GLASS_MENU_X, dy = py - GLASS_MENU_Y;
        menu = dx * dx + dy * dy < 30.0f * 30.0f;
    } else if (st->face == FACE_HUD) {
        menu = px >= 374.0f && px <= 454.0f && py >= 404.0f && py <= 456.0f;
    } else {
        const float dx = px - KNOB_X, dy = py - KNOB_Y;
        const float r = st->knob_r + 14.0f;
        menu = dx * dx + dy * dy < r * r;
    }
    return menu ? ATTITUDE_HIT_MENU : ATTITUDE_HIT_FACE;
}

/* ---------- Hardware parts ------------------------------------------------- */

void part_screw(const target_t *t, float x, float y, float r, rgb_t color, screw_kind_t kind,
                uint32_t seed)
{
    if (kind == SCREW_NONE) {
        return;
    }
    fill_circle(t, (pt_t) { x + 1.0f, y + 2.0f }, r + 1.5f, black, 0.6f);
    const float a = hash01((int)x, (int)y, seed) * 3.14159f;
    const float ca = cosf(a), sa = sinf(a);
    const float slot_half = r * 0.30f * 0.5f + 0.5f;
    const rgb_t slot = RGB(0x060606);
    int x0, y0, x1, y1;
    if (!clip_box(t, x - r, y - r, x + r, y + r, &x0, &y0, &x1, &y1)) {
        return;
    }
    for (int j = y0; j < y1; ++j) {
        const float dy = (float)j + 0.5f - y;
        for (int i = x0; i < x1; ++i) {
            const float dx = (float)i + 0.5f - x;
            const float d = sqrtf(dx * dx + dy * dy);
            const float cov = clampf(r - d + 0.5f, 0.0f, 1.0f);
            if (cov <= 0.0f) {
                continue;
            }
            /* Domed head lit from the top left. */
            const float lam = d > 0.01f ? -(dx + dy) / (1.4142f * d) : 0.0f;
            rgb_t c = shade(color, 1.0f + 0.45f * lam * (d / r));
            if (d > r - 1.6f && lam > 0.2f) {
                c = mix(c, white, 0.18f * lam);
            }
            float s_cov = 0.0f;
            const float along = fabsf(dx * ca + dy * sa);
            const float across = fabsf(-dx * sa + dy * ca);
            if (along < r * 0.74f) {
                s_cov = clampf(slot_half - across, 0.0f, 1.0f);
            }
            if (kind == SCREW_PHILLIPS) {
                const float along2 = fabsf(-dx * sa + dy * ca);
                const float across2 = fabsf(dx * ca + dy * sa);
                if (along2 < r * 0.74f) {
                    s_cov = fmaxf(s_cov, clampf(slot_half - across2, 0.0f, 1.0f));
                }
            }
            if (s_cov > 0.0f) {
                c = mix(c, slot, s_cov);
            }
            blend(t, i, j, c, cov);
        }
    }
}

void part_knob(const target_t *t, float x, float y, float r, rgb_t color, rgb_t text,
               const char *const labels[3], const font_t *font)
{
    fill_circle(t, (pt_t) { x + 2.0f, y + 4.0f }, r + 3.0f, black, 0.65f);
    int x0, y0, x1, y1;
    if (clip_box(t, x - r, y - r, x + r, y + r, &x0, &y0, &x1, &y1)) {
        const float period = 6.2831853f / 48.0f;
        for (int j = y0; j < y1; ++j) {
            const float dy = (float)j + 0.5f - y;
            for (int i = x0; i < x1; ++i) {
                const float dx = (float)i + 0.5f - x;
                const float d = sqrtf(dx * dx + dy * dy);
                const float cov = clampf(r - d + 0.5f, 0.0f, 1.0f);
                if (cov <= 0.0f) {
                    continue;
                }
                const float lam = d > 0.01f ? -(dx + dy) / (1.4142f * d) : 0.0f;
                rgb_t c;
                if (d > r * 0.78f) {
                    /* Knurled rim. */
                    const float k = atan2f(dy, dx) / period;
                    const float frac = k - floorf(k);
                    const float dist = fminf(frac, 1.0f - frac) * period * d;
                    const float notch = clampf(1.3f - dist, 0.0f, 1.0f);
                    c = shade(color, (1.0f + 0.3f * lam) * (1.0f - 0.55f * notch));
                } else if (d > r * 0.70f) {
                    c = shade(color, 0.55f + 0.2f * lam);
                } else {
                    c = shade(color, 0.82f * (1.0f + 0.3f * lam * d / (r * 0.7f)));
                    if (d > r * 0.70f - 1.8f && lam > 0.3f) {
                        c = mix(c, white, 0.15f * lam);
                    }
                }
                blend(t, i, j, c, cov);
            }
        }
    }
    if (labels && labels[0]) {
        int n = 0;
        while (n < 3 && labels[n]) {
            ++n;
        }
        const float step = font->h * 1.35f;
        for (int i = 0; i < n; ++i) {
            draw_label(t, labels[i], x, y + ((float)i - (float)(n - 1) * 0.5f) * step, 0, font, text);
        }
    } else {
        const pt_t arrow[4] = {
            { x, y - r * 0.5f }, { x + r * 0.22f, y + r * 0.15f },
            { x, y + r * 0.02f }, { x - r * 0.22f, y + r * 0.15f },
        };
        /* Concave arrow head as two convex halves. */
        const pt_t left[3] = { arrow[0], arrow[2], arrow[3] };
        const pt_t right[3] = { arrow[0], arrow[1], arrow[2] };
        fill_convex(t, left, 3, text, NO_CLIP);
        fill_convex(t, right, 3, text, NO_CLIP);
    }
}

/* ---------- Background: panel, case, bezel, hardware and wear -------------- */

#define GRID_STEP   8
#define GRID_N      (SCREEN / GRID_STEP + 2)

typedef struct {
    const style_t *st;
    const style_palette_t *p;
    float wear;
    uint32_t seed;
    float *mott;        /* Coarse noise grids, GRID_N x GRID_N; NULL without wear. */
    float *grime;
} bg_ctx_t;

static float grid_sample(const float *g, int x, int y)
{
    const float gx = ((float)x + 0.5f) / GRID_STEP;
    const float gy = ((float)y + 0.5f) / GRID_STEP;
    const int ix = (int)gx;
    const int iy = (int)gy;
    const float fx = gx - (float)ix;
    const float fy = gy - (float)iy;
    const float *r0 = g + (size_t)iy * GRID_N + (size_t)ix;
    const float *r1 = r0 + GRID_N;
    const float top = r0[0] + (r0[1] - r0[0]) * fx;
    const float bot = r1[0] + (r1[1] - r1[0]) * fx;
    return top + (bot - top) * fy;
}

static bool bg_grids_build(bg_ctx_t *c)
{
    c->mott = malloc(sizeof(float) * GRID_N * GRID_N);
    c->grime = malloc(sizeof(float) * GRID_N * GRID_N);
    if (!c->mott || !c->grime) {
        free(c->mott);
        free(c->grime);
        c->mott = c->grime = NULL;
        return false;
    }
    for (int j = 0; j < GRID_N; ++j) {
        for (int i = 0; i < GRID_N; ++i) {
            const float x = (float)(i * GRID_STEP);
            const float y = (float)(j * GRID_STEP);
            c->mott[j * GRID_N + i] = fbm(x, y, 120.0f, 4, c->seed);
            c->grime[j * GRID_N + i] = fbm(x, y, 220.0f, 3, c->seed + 1u);
        }
    }
    return true;
}

static void bg_grids_free(bg_ctx_t *c)
{
    free(c->mott);
    free(c->grime);
    c->mott = c->grime = NULL;
}

/* Mottling, grime, worn edges with bare metal and specks. chip_d is the
 * distance to the nearest paint edge, scaled so 1.0 is well inside. */
static rgb_t apply_wear(const bg_ctx_t *c, rgb_t col, float chip_d, int x, int y)
{
    const float level = c->wear;
    const float mott = grid_sample(c->mott, x, y);
    const float grime = grid_sample(c->grime, x, y);
    float k = 1.0f + (mott - 0.5f) * 0.16f * level;
    k *= 1.0f - fmaxf(grime - 0.56f, 0.0f) * 0.7f * level;
    const float add = (mott - 0.5f) * 6.0f * level;
    float r = col.r * k + add;
    float g = col.g * k + add;
    float b = col.b * k + add;
    if (chip_d < 0.75f) {
        const float n = fbm((float)x, (float)y, 7.0f, 3, c->seed + 3u);
        const float thr = 0.66f + clampf(chip_d, 0.0f, 4.0f) * 0.55f - 0.12f * level;
        const float chip = clampf((n - thr) * 14.0f, 0.0f, 1.0f);
        const float rim = clampf((n - thr + 0.035f) * 14.0f, 0.0f, 1.0f) - chip;
        const float m = 0.8f + 0.4f * n;
        const float keep = 1.0f - rim * 0.35f;
        r = r * keep * (1.0f - chip) + c->p->metal.r * m * chip;
        g = g * keep * (1.0f - chip) + c->p->metal.g * m * chip;
        b = b * keep * (1.0f - chip) + c->p->metal.b * m * chip;
    }
    if (hash01(x, y, c->seed + 4u) > 0.9988f) {
        const float s = 1.0f - 0.55f * level;
        r *= s;
        g *= s;
        b *= s;
    }
    return (rgb_t) { clamp_u8(r), clamp_u8(g), clamp_u8(b) };
}

static rgb_t bg_pixel(const bg_ctx_t *c, int x, int y)
{
    const style_t *st = c->st;
    const style_palette_t *p = c->p;
    const float px = (float)x + 0.5f;
    const float py = (float)y + 0.5f;
    const float fx = px - CX;
    const float fy = py - CY;
    const float r = sqrtf(fx * fx + fy * fy);
    rgb_t col = p->panel;
    if (st->face != FACE_ROUND) {
        return col;
    }
    if (r < FACE_R - 1.0f) {
        return p->ground;   /* Hidden under the card. */
    }
    float chip_d = -sd_rrect(px, py, 0.0f, 0.0f, (float)SCREEN, (float)SCREEN, 60.0f) / 7.0f;
    if (st->case_kind == CASE_BOX) {
        const float d = sd_rrect(px, py, 14.0f, 14.0f, 466.0f, 466.0f, 46.0f);
        if (d > 0.0f && d < 9.0f) {
            col = shade(col, 1.0f - 0.35f * (1.0f - d / 9.0f));
        }
        const float cov = clampf(0.5f - d, 0.0f, 1.0f);
        if (cov > 0.0f) {
            /* Case lit from the top left: a bright upper edge. */
            rgb_t box = p->box;
            if (d > -2.5f && (fx + fy) < 0.0f) {
                box = shade(box, 1.35f);
            }
            col = mix(col, box, cov);
            if (d < 0.0f) {
                chip_d = -d / 5.0f;
            }
        }
    } else if (st->case_kind == CASE_OUTLINE) {
        const float d = fabsf(sd_rrect(px, py, 10.0f, 10.0f, 470.0f, 470.0f, 52.0f));
        col = mix(col, p->box, clampf(2.0f - d, 0.0f, 1.0f));
    }
    if (st->bezel_out > 0.0f) {
        /* Soft shadow under the bezel, offset downwards. */
        const float sy = fy - 5.0f;
        const float rs = sqrtf(fx * fx + sy * sy);
        const float so = st->bezel_out + 3.0f;
        if (rs < so + 7.0f) {
            col = shade(col, 1.0f - 0.55f * clampf((so + 7.0f - rs) / 10.0f, 0.0f, 1.0f));
        }
        const float cov = clampf(st->bezel_out - r + 0.5f, 0.0f, 1.0f);
        if (cov > 0.0f) {
            const float lam = r > 0.01f ? -(fx + fy) / (1.4142f * r) : 0.0f;
            rgb_t b = shade(p->bezel, 1.0f + 0.22f * lam);
            if (st->knurled_bezel && r > st->bezel_out - 7.0f) {
                const float period = 6.2831853f / 160.0f;
                const float k = atan2f(fy, fx) / period;
                const float frac = k - floorf(k);
                const float dist = fminf(frac, 1.0f - frac) * period * r;
                b = shade(b, 1.0f - 0.5f * clampf(1.2f - dist, 0.0f, 1.0f));
            }
            if (fabsf(r - (st->bezel_out - 1.5f)) < 1.5f && lam > 0.2f) {
                b = mix(b, white, 0.16f * lam);
            }
            if (r < st->bezel_in + 3.0f) {
                b = shade(b, 0.55f);    /* Inner lip in shadow. */
            }
            col = mix(col, b, cov);
            chip_d = fminf(st->bezel_out - r, r - st->bezel_in) / 6.0f;
        }
    }
    if (r < FACE_R + 1.0f) {
        return p->ground;
    }
    if (c->mott) {
        col = apply_wear(c, col, chip_d, x, y);
    }
    return col;
}

/* Thin handling scratches on painted parts outside the face. */
static void draw_scratches(const target_t *t, const bg_ctx_t *c)
{
    rng_t rng = { c->seed * 2654435761u + 12345u };
    const int count = (int)(240.0f * c->wear);
    const float face2 = (FACE_R + 6.0f) * (FACE_R + 6.0f);
    for (int i = 0, tries = 0; i < count && tries < count * 20; ++tries) {
        float x = rng_range(&rng, 0.0f, (float)SCREEN);
        float y = rng_range(&rng, 0.0f, (float)SCREEN);
        if ((x - CX) * (x - CX) + (y - CY) * (y - CY) < face2) {
            continue;
        }
        ++i;
        float a = 0.35f + rng_gauss(&rng) * 0.9f;
        const float len = rng_range(&rng, 4.0f, 45.0f) / 3.0f;
        const float alpha = rng_range(&rng, 0.16f, 0.6f) * 0.32f * c->wear;
        const float w = rng_next(&rng) < 0.8f ? 0.8f : 1.5f;
        for (int k = 0; k < 3; ++k) {
            a += rng_gauss(&rng) * 0.08f;
            const pt_t p0 = { x, y };
            x += cosf(a) * len;
            y += sinf(a) * len;
            stroke_segment_a(t, p0, (pt_t) { x, y }, w, white, alpha, NO_CLIP);
        }
    }
}

static void draw_background_extras(const target_t *t, const style_t *st, const style_palette_t *p,
                                   uint32_t seed)
{
    if (st->face == FACE_ROUND) {
        const float s = st->screw_inset;
        const float far = (float)SCREEN - s;
        part_screw(t, s, s, st->screw_r, p->screw, st->screws, seed);
        part_screw(t, far, s, st->screw_r, p->screw, st->screws, seed + 1u);
        part_screw(t, s, far, st->screw_r, p->screw, st->screws, seed + 2u);
        const font_t knob_font = { 8.0f, 1.4f, 0.85f };
        const float kx = st->case_kind == CASE_BOX ? KNOB_X - 4.0f : KNOB_X;
        part_knob(t, kx, kx, st->knob_r, p->knob, p->knob_text, st->knob_label, &knob_font);
        if (st->stand) {
            draw_label(t, "STBY PWR", 132.0f, 454.0f, 0, &st->small, p->label);
        }
    } else if (st->face == FACE_RECT) {
        for (int i = 0; i < 2; ++i) {
            const float cx = i == 0 ? 96.0f : 384.0f;
            fill_rrect(t, cx - 52.0f, READOUT_Y - 16.0f, cx + 52.0f, READOUT_Y + 16.0f, 3.0f, black, 1.0f);
            stroke_rrect(t, cx - 52.0f, READOUT_Y - 16.0f, cx + 52.0f, READOUT_Y + 16.0f, 3.0f, 2.0f, p->marks);
        }
        draw_label(t, "ROLL", 96.0f, 20.0f, 0, &st->small, p->label);
        draw_label(t, "PITCH", 384.0f, 20.0f, 0, &st->small, p->label);
        const pt_t m = { GLASS_MENU_X, GLASS_MENU_Y };
        stroke_circle(t, m, 16.0f, 2.0f, p->marks);
        for (int k = -1; k <= 1; ++k) {
            const float yy = m.y + (float)k * 5.0f;
            stroke_segment(t, (pt_t) { m.x - 7.0f, yy }, (pt_t) { m.x + 7.0f, yy }, 2.0f, p->marks,
                           NO_CLIP);
        }
    } else {
        draw_label(t, "BANK", 74.0f, 272.0f, 0, &st->small, p->marks);
        draw_label(t, "PITCH", 406.0f, 272.0f, 0, &st->small, p->marks);
        stroke_rrect(t, 384.0f, 418.0f, 444.0f, 442.0f, 0.0f, 2.0f, p->marks);
        draw_label(t, "MENU", 414.0f, 430.0f, 0, &st->small, p->marks);
    }
}

/* Everything that never moves under the face, for one style/mode/finish. */
static void draw_background(const target_t *t, const style_t *st, const style_palette_t *p,
                            float wear, uint32_t seed, bool with_grids)
{
    bg_ctx_t c = { .st = st, .p = p, .wear = wear, .seed = seed };
    if (wear > 0.0f && with_grids && !bg_grids_build(&c)) {
        c.wear = 0.0f;
    }
    if (!c.mott) {
        c.wear = 0.0f;
    }
    for (int y = t->y0; y < t->y1; ++y) {
        for (int x = t->x0; x < t->x1; ++x) {
            put(t, x, y, bg_pixel(&c, x, y));
        }
    }
    if (c.wear > 0.0f) {
        draw_scratches(t, &c);
    }
    draw_background_extras(t, st, p, seed);
    bg_grids_free(&c);
}

/* ---------- Static marks over the card ------------------------------------- */

static pt_t tube_point(float angle_rad, float radius)
{
    return (pt_t) { CX + radius * sinf(angle_rad), TUBE_CY + radius * cosf(angle_rad) };
}

/* The tube never moves: its coverage is computed once into a small mask. */
#define TUBE_BOX_X0     159
#define TUBE_BOX_Y0     380
#define TUBE_BOX_W      162
#define TUBE_BOX_H      46

static void draw_tube(const target_t *t, const style_palette_t *p)
{
    int x0, y0, x1, y1;
    if (clip_box(t, (float)TUBE_BOX_X0 + 1.0f, (float)TUBE_BOX_Y0 + 1.0f,
                 (float)(TUBE_BOX_X0 + TUBE_BOX_W) - 1.0f, (float)(TUBE_BOX_Y0 + TUBE_BOX_H) - 1.0f,
                 &x0, &y0, &x1, &y1)) {
        const float end_s = TUBE_R * TUBE_HALF_DEG * DEG_TO_RAD;
        for (int y = y0; y < y1; ++y) {
            const float dy = (float)y + 0.5f - TUBE_CY;
            for (int x = x0; x < x1; ++x) {
                const float dx = (float)x + 0.5f - CX;
                const float rho = sqrtf(dx * dx + dy * dy);
                const float s = fabsf(atan2f(dx, dy)) * TUBE_R;
                float d = fabsf(rho - TUBE_R);
                if (s > end_s) {
                    const float e = s - end_s;
                    d = sqrtf(e * e + d * d);
                }
                const float edge = clampf(TUBE_HALF_W + 1.0f - d + 0.5f, 0.0f, 1.0f);
                if (edge <= 0.0f) {
                    continue;
                }
                const float body = clampf(TUBE_HALF_W - 0.5f - d + 0.5f, 0.0f, 1.0f);
                blend(t, x, y, mix(p->tube_line, p->tube, body), edge);
            }
        }
    }
    const float wire = TUBE_WIRE_PX / TUBE_R;
    for (int side = -1; side <= 1; side += 2) {
        stroke_segment(t, tube_point(side * wire, TUBE_R - TUBE_HALF_W - 1.0f),
                       tube_point(side * wire, TUBE_R + TUBE_HALF_W + 1.0f), 2.0f,
                       p->tube_line, NO_CLIP);
    }
}

static void draw_classic_aircraft(const target_t *t, rgb_t color)
{
    static const pt_t left[4] = { { 112, 236 }, { 206, 236 }, { 206, 246 }, { 118, 246 } };
    static const pt_t right[4] = { { 368, 236 }, { 362, 246 }, { 274, 246 }, { 274, 236 } };
    static const pt_t arm_l[4] = { { 206, 236 }, { 240, 262 }, { 240, 272 }, { 206, 246 } };
    static const pt_t arm_r[4] = { { 240, 262 }, { 274, 236 }, { 274, 246 }, { 240, 272 } };
    fill_convex(t, left, 4, color, NO_CLIP);
    fill_convex(t, right, 4, color, NO_CLIP);
    fill_convex(t, arm_l, 4, color, NO_CLIP);
    fill_convex(t, arm_r, 4, color, NO_CLIP);
    fill_circle(t, (pt_t) { CX, 241.0f }, 6.0f, color, 1.0f);
}

static void draw_marks_round(const target_t *t, const style_t *st, const style_palette_t *p)
{
    if (st->ladder == LADDER_SOVIET) {
        /* Fixed bank scale numbered every 15 degrees; the aircraft carries the index. */
        static const int marks[] = { 0, 15, 30, 45, 60 };
        char num[4];
        for (size_t i = 0; i < sizeof(marks) / sizeof(marks[0]); ++i) {
            for (int side = -1; side <= 1; side += 2) {
                const int a = marks[i] * side;
                if (marks[i] == 0 && side > 0) {
                    continue;
                }
                const frame_t f = make_frame(CX, CY, -(float)a);
                fill_bar(t, &f, -1.5f, -FACE_R - 2.0f, 1.5f, marks[i] == 0 ? -184.0f : -176.0f,
                         p->marks, FACE_CLIP);
                if (marks[i] != 0) {
                    snprintf(num, sizeof(num), "%d", marks[i]);
                    const float rad = (float)a * DEG_TO_RAD;
                    draw_label(t, num, CX + 160.0f * sinf(rad), CY - 160.0f * cosf(rad), 0,
                               &st->small, p->marks);
                }
            }
        }
        /* Lower left, clear of the ladder window, the tube and the flag. */
        draw_label(t, "КРЕН", 112.0f, 340.0f, 0, &st->small, p->marks);
    } else {
        static const int ticks[] = { -60, -30, -20, -10, 10, 20, 30, 60 };
        const bool modern = st->stand;
        for (size_t i = 0; i < sizeof(ticks) / sizeof(ticks[0]); ++i) {
            const int a = ticks[i];
            const bool big = (a % 30) == 0;
            const float w = big ? (modern ? 5.0f : 4.5f) : (modern ? 3.5f : 3.0f);
            const frame_t f = make_frame(CX, CY, -(float)a);
            fill_bar(t, &f, -w * 0.5f, -FACE_R - 2.0f, w * 0.5f, big ? -168.0f : -182.0f,
                     p->marks, FACE_CLIP);
        }
        /* Early-warning triangles at 45 degrees, before the 60-degree limit. */
        static const float warn[6] = { 0.0f, -182.0f, -8.0f, -198.0f, 8.0f, -198.0f };
        for (int side = -1; side <= 1; side += 2) {
            const frame_t f = make_frame(CX, CY, (float)(-45 * side));
            fill_poly_frame(t, &f, warn, 3, p->marks, FACE_CLIP);
        }
        static const float zero[6] = { 0.0f, -178.0f, -12.0f, -201.0f, 12.0f, -201.0f };
        const frame_t f0 = make_frame(CX, CY, 0.0f);
        fill_poly_frame(t, &f0, zero, 3, p->marks, FACE_CLIP);
        if (st->glide_dots) {
            for (int k = -2; k <= 2; ++k) {
                if (k != 0) {
                    fill_circle(t, (pt_t) { 60.0f, CY + (float)k * 34.0f }, 5.0f, p->marks, 1.0f);
                }
            }
        }
        if (st->stand) {
            const pt_t stand[4] = {
                { CX - 14.0f, CY + 120.0f }, { CX + 14.0f, CY + 120.0f },
                { CX + 26.0f, CY + 150.0f }, { CX - 26.0f, CY + 150.0f },
            };
            fill_convex(t, stand, 4, p->tube, NO_CLIP);
            stroke_segment(t, (pt_t) { CX, 272.0f }, (pt_t) { CX, CY + 120.0f }, 4.0f, p->tube,
                           NO_CLIP);
        }
        draw_classic_aircraft(t, p->aircraft);
    }
    if (st->tube) {
        draw_tube(t, p);
    }
}

static void draw_marks_rect(const target_t *t, const style_palette_t *p)
{
    const pt_t c = { CX, CY };
    stroke_arc(t, c, PFD_CLIP_R, 210.0f, 330.0f, 2.0f, p->marks, NO_CLIP);
    static const int ticks[] = { 10, 20, 30, 45, 60 };
    for (size_t i = 0; i < sizeof(ticks) / sizeof(ticks[0]); ++i) {
        for (int side = -1; side <= 1; side += 2) {
            const frame_t f = make_frame(CX, CY, (float)(-ticks[i] * side));
            const bool big = ticks[i] == 30 || ticks[i] == 60;
            fill_bar(t, &f, -1.0f, -PFD_CLIP_R - 1.0f, 1.0f, big ? -158.0f : -162.0f, p->marks,
                     NO_CLIP);
        }
    }
    const pt_t index[3] = { { CX, CY - 172.0f }, { CX - 10.0f, CY - 187.0f }, { CX + 10.0f, CY - 187.0f } };
    fill_convex(t, index, 3, p->marks, NO_CLIP);
    /* Aircraft symbol: yellow bars with a black outline. */
    static const float bars[2][2] = { { -130.0f, -46.0f }, { 46.0f, 130.0f } };
    for (int i = 0; i < 2; ++i) {
        fill_rrect(t, CX + bars[i][0] - 2.0f, CY - 7.0f, CX + bars[i][1] + 2.0f, CY + 7.0f, 2.0f, black, 1.0f);
        fill_rrect(t, CX + bars[i][0], CY - 5.0f, CX + bars[i][1], CY + 5.0f, 1.0f, p->aircraft, 1.0f);
    }
    fill_rrect(t, CX - 8.0f, CY - 8.0f, CX + 8.0f, CY + 8.0f, 2.0f, black, 1.0f);
    fill_rrect(t, CX - 6.0f, CY - 6.0f, CX + 6.0f, CY + 6.0f, 1.0f, p->aircraft, 1.0f);
}

static void draw_marks_hud(const target_t *t, const style_palette_t *p)
{
    const rgb_t g = p->marks;
    const pt_t c = { CX, CY };
    stroke_circle(t, c, 11.0f, 2.0f, g);
    for (int dx = -1; dx <= 1; dx += 2) {
        stroke_segment(t, (pt_t) { CX + dx * 11.0f, CY }, (pt_t) { CX + dx * 30.0f, CY }, 2.0f, g, NO_CLIP);
    }
    stroke_segment(t, (pt_t) { CX, CY - 11.0f }, (pt_t) { CX, CY - 22.0f }, 2.0f, g, NO_CLIP);
    /* Readout frames (inside the face, so they belong to the overlay). */
    stroke_rrect(t, 40.0f, CY - 14.0f, 108.0f, CY + 14.0f, 0.0f, 2.0f, g);
    stroke_rrect(t, 372.0f, CY - 14.0f, 440.0f, CY + 14.0f, 0.0f, 2.0f, g);
    static const int ticks[] = { 0, 10, 20, 30, 45 };
    for (size_t i = 0; i < sizeof(ticks) / sizeof(ticks[0]); ++i) {
        for (int side = -1; side <= 1; side += 2) {
            if (ticks[i] == 0 && side > 0) {
                continue;
            }
            const frame_t f = make_frame(CX, CY, (float)(ticks[i] * side));
            const bool big = ticks[i] == 0 || ticks[i] == 30;
            fill_bar(t, &f, -1.0f, big ? 186.0f : 192.0f, 1.0f, 200.0f, g, NO_CLIP);
        }
    }
}

static void draw_marks(const target_t *t, const style_t *st, const style_palette_t *p)
{
    switch (st->face) {
    case FACE_ROUND:
        draw_marks_round(t, st, p);
        break;
    case FACE_RECT:
        draw_marks_rect(t, p);
        break;
    default:
        draw_marks_hud(t, p);
        break;
    }
}

/* ---------- Cached layers --------------------------------------------------- */

#define LABEL_COUNT 10      /* Ladder labels "10".."90" at index 1..9. */

typedef struct {
    bool valid;
    unsigned style;
    bool night;
    bool worn;
    uint32_t used;          /* LRU stamp. */
    uint16_t *bg;           /* Full-screen RGB565 background. */
    uint16_t *ov_color;     /* Full-screen overlay colour and coverage. */
    uint8_t *ov_alpha;
    /* Overlay packed as runs of visible pixels: colour | coverage << 16. */
    uint32_t span_first[SCREEN + 1];
    struct ov_span *spans;
    uint32_t *span_px;
} layer_set_t;

typedef struct ov_span {
    uint16_t x0;
    uint16_t n;
    uint32_t off;
} ov_span_t;

/* A few recent style/mode/finish combinations stay baked, so switching back
 * (for example day and night) is instant. About 1.2 MB of PSRAM each. */
#define LAYER_SETS 4

typedef struct {
    layer_set_t sets[LAYER_SETS];
    layer_set_t *cur;       /* NULL without memory: slow path. */
    bool valid;
    unsigned style;
    bool night;
    bool worn;
    uint32_t clock;
    int sprite_style;
    sprite_t digits[LABEL_COUNT];
    sprite_t word_up;
    sprite_t word_down;
    sprite_t readout[16];   /* Digital readout characters, see READOUT_CHARS. */
    float readout_w[16];
} layer_cache_t;

#define READOUT_CHARS "0123456789+-.^LR"    /* '^' stands for the degree sign. */
static const font_t glass_readout_font = { 18.0f, 2.4f, 0.90f };
static const font_t hud_readout_font = { 16.0f, 2.2f, 0.85f };

/* Built and read on the render task only. */
static layer_cache_t cache = { .sprite_style = -1 };
static float style_wear(const style_t *st, bool worn)
{
    return worn ? st->wear_used : 0.0f;
}

static void box_blur(uint8_t *a, uint8_t *tmp, int radius)
{
    const int n = 2 * radius + 1;
    for (int y = 0; y < SCREEN; ++y) {
        const uint8_t *src = a + (size_t)y * SCREEN;
        uint8_t *dst = tmp + (size_t)y * SCREEN;
        int sum = 0;
        for (int x = -radius; x <= radius; ++x) {
            sum += src[x < 0 ? 0 : x];
        }
        for (int x = 0; x < SCREEN; ++x) {
            dst[x] = (uint8_t)(sum / n);
            const int add = x + radius + 1 < SCREEN ? x + radius + 1 : SCREEN - 1;
            const int sub = x - radius > 0 ? x - radius : 0;
            sum += src[add] - src[sub];
        }
    }
    /* Vertical pass row by row with running column sums (PSRAM friendly). */
    int sums[SCREEN];
    for (int x = 0; x < SCREEN; ++x) {
        int sum = 0;
        for (int y = -radius; y <= radius; ++y) {
            sum += tmp[(size_t)(y < 0 ? 0 : y) * SCREEN + x];
        }
        sums[x] = sum;
    }
    for (int y = 0; y < SCREEN; ++y) {
        uint8_t *dst = a + (size_t)y * SCREEN;
        const int add = y + radius + 1 < SCREEN ? y + radius + 1 : SCREEN - 1;
        const int sub = y - radius > 0 ? y - radius : 0;
        const uint8_t *ra = tmp + (size_t)add * SCREEN;
        const uint8_t *rs = tmp + (size_t)sub * SCREEN;
        for (int x = 0; x < SCREEN; ++x) {
            dst[x] = (uint8_t)(sums[x] / n);
            sums[x] += ra[x] - rs[x];
        }
    }
}

typedef struct {
    float r, g, b, a;
} rgba_t;

static inline rgba_t over(rgba_t dst, rgb_t src, float a)
{
    if (a <= 0.0f) {
        return dst;
    }
    const float ao = a + dst.a * (1.0f - a);
    const float kd = dst.a * (1.0f - a) / ao;
    const float ks = a / ao;
    return (rgba_t) { src.r * ks + dst.r * kd, src.g * ks + dst.g * kd, src.b * ks + dst.b * kd, ao };
}

/* Rim shading, glow, cover-glass reflection and dust around the marks. */
static void finish_overlay(const style_t *st, const style_palette_t *p, bool night, float wear,
                           uint32_t seed)
{
    uint16_t *color = cache.cur->ov_color;
    uint8_t *alpha = cache.cur->ov_alpha;
    const bool glow = night ? st->glow_night : st->glow_day;
    const bool round = st->face == FACE_ROUND;
    uint8_t *halo = NULL;
    if (glow) {
        halo = malloc((size_t)SCREEN * SCREEN);
        uint8_t *tmp = malloc((size_t)SCREEN * SCREEN);
        if (halo && tmp) {
            memcpy(halo, alpha, (size_t)SCREEN * SCREEN);
            box_blur(halo, tmp, 3);
            box_blur(halo, tmp, 3);
        } else {
            free(halo);
            halo = NULL;
        }
        free(tmp);
    }
    if (!round && !halo) {
        return;
    }
    const float glow_k = night ? 0.85f : 0.6f;
    const float glass_k = st->glass * 0.30f;
    for (int y = 0; y < SCREEN; ++y) {
        const float py = (float)y + 0.5f;
        for (int x = 0; x < SCREEN; ++x) {
            const size_t i = (size_t)y * SCREEN + x;
            const float px = (float)x + 0.5f;
            const float fx = px - CX;
            const float fy = py - CY;
            const float r2 = fx * fx + fy * fy;
            const bool in_face = round && r2 < (FACE_R + 1.0f) * (FACE_R + 1.0f);
            if (!in_face && !(halo && halo[i])) {
                continue;
            }
            if (in_face && alpha[i] == 0 && !(halo && halo[i])) {
                /* Interior pixels away from the rim and the reflection stay clear. */
                const float gx = px - (CX + 30.0f), gy = py - (CY + 36.0f);
                const float rim0 = FACE_R - RIM_W;
                if (r2 < rim0 * rim0 && gx * gx + gy * gy < 214.0f * 214.0f) {
                    continue;
                }
            }
            rgba_t acc = { 0.0f, 0.0f, 0.0f, 0.0f };
            float aw = 0.0f;
            if (in_face) {
                const float r = sqrtf(r2);
                const float edge = clampf(FACE_R - r + 0.5f, 0.0f, 1.0f);
                if (st->sphere > 0.0f) {
                    /* Light from the top left: the rim darkens most at the bottom right. */
                    const float tt = clampf((r - (FACE_R - RIM_W)) / RIM_W, 0.0f, 1.0f);
                    const float lam = r > 1.0f ? (fx + fy) / (1.4142f * r) : 0.0f;
                    const float av = st->sphere * (0.75f + 0.45f * lam) * tt * sqrtf(tt) * edge;
                    if (av > 0.02f) {
                        acc = over(acc, black, av);
                    }
                }
                if (glass_k > 0.0f) {
                    const float gx = px - (CX + 30.0f), gy = py - (CY + 36.0f);
                    const float cres = clampf((sqrtf(gx * gx + gy * gy) - 214.0f) / 30.0f, 0.0f, 1.0f) *
                                       clampf((FACE_R - r) / 24.0f, 0.0f, 1.0f);
                    aw = cres * glass_k;

                    aw *= edge;
                    if (aw < 0.03f) {
                        aw = 0.0f;
                    }
                }
            }
            const float am = alpha[i] * (1.0f / 255.0f);
            if (halo && am < 1.0f) {
                acc = over(acc, p->marks, halo[i] * (1.0f / 255.0f) * glow_k);
            }
            if (am > 0.0f) {
                acc = over(acc, unpack565(color[i]), am);
            }
            if (aw > 0.0f) {
                acc = over(acc, white, aw);
            }
            const rgb_t out = { clamp_u8(acc.r), clamp_u8(acc.g), clamp_u8(acc.b) };
            const uint8_t a8 = clamp_u8(acc.a * 255.0f);
            alpha[i] = a8 < 3 ? 0 : a8;
            color[i] = pack565(out);
        }
    }
    free(halo);
    if (round && wear > 0.0f && st->glass > 0.0f) {
        /* Dust specks and faint hairline scratches on the cover glass. */
        const target_t layer = {
            .pixels = (uint8_t *)color, .stride = SCREEN * sizeof(uint16_t),
            .x0 = 0, .y0 = 0, .x1 = SCREEN, .y1 = SCREEN, .alpha = alpha,
        };
        rng_t rng = { seed * 747796405u + 2891336453u };
        const int dust = (int)(170.0f * wear);
        for (int k = 0; k < dust; ++k) {
            const float a = rng_range(&rng, 0.0f, 6.2831853f);
            const float rr = sqrtf(rng_next(&rng)) * (FACE_R - 4.0f);
            const float size = rng_range(&rng, 0.5f, 1.4f);
            fill_circle(&layer, (pt_t) { CX + rr * cosf(a), CY + rr * sinf(a) }, size, white,
                        rng_range(&rng, 0.15f, 0.45f));
        }
        const int lines = (int)(26.0f * wear);
        for (int k = 0; k < lines; ++k) {
            const float a = rng_range(&rng, 0.0f, 6.2831853f);
            const float rr = sqrtf(rng_next(&rng)) * (FACE_R - 20.0f);
            const pt_t p0 = { CX + rr * cosf(a), CY + rr * sinf(a) };
            const float d = 0.3f + rng_gauss(&rng) * 0.6f;
            const float len = rng_range(&rng, 10.0f, 50.0f);
            stroke_segment_a(&layer, p0, (pt_t) { p0.x + cosf(d) * len, p0.y + sinf(d) * len }, 0.7f,
                             white, rng_range(&rng, 0.10f, 0.22f), FACE_CLIP);
        }
    }
}

#define SPAN_MERGE_GAP 6    /* Bridge short transparent gaps inside a run. */

/* Pack the overlay into per-row runs so the frame composite reads only
 * visible pixels from PSRAM. */
static void overlay_spans(void)
{
    layer_set_t *L = cache.cur;
    free(L->spans);
    free(L->span_px);
    L->spans = NULL;
    L->span_px = NULL;
    size_t nspans = 0;
    size_t npx = 0;
    for (int pass = 0; pass < 2; ++pass) {
        size_t si = 0;
        size_t pi = 0;
        for (int y = 0; y < SCREEN; ++y) {
            const uint8_t *row = L->ov_alpha + (size_t)y * SCREEN;
            const uint16_t *col = L->ov_color + (size_t)y * SCREEN;
            L->span_first[y] = (uint32_t)si;
            int x = 0;
            while (x < SCREEN) {
                while (x < SCREEN && row[x] == 0) {
                    ++x;
                }
                if (x >= SCREEN) {
                    break;
                }
                const int x0 = x;
                int last = x;
                while (x < SCREEN && x - last <= SPAN_MERGE_GAP) {
                    if (row[x]) {
                        last = x;
                    }
                    ++x;
                }
                const int n = last - x0 + 1;
                if (pass == 1) {
                    L->spans[si] = (ov_span_t) { (uint16_t)x0, (uint16_t)n, (uint32_t)pi };
                    for (int k = 0; k < n; ++k) {
                        L->span_px[pi + (size_t)k] = (uint32_t)col[x0 + k] | ((uint32_t)row[x0 + k] << 16);
                    }
                }
                ++si;
                pi += (size_t)n;
                x = last + 1;
            }
        }
        L->span_first[SCREEN] = (uint32_t)si;
        if (pass == 0) {
            nspans = si;
            npx = pi;
            L->spans = malloc((nspans ? nspans : 1) * sizeof(ov_span_t));
            L->span_px = malloc((npx ? npx : 1) * sizeof(uint32_t));
            if (!L->spans || !L->span_px) {
                free(L->spans);
                free(L->span_px);
                L->spans = NULL;
                L->span_px = NULL;
                return;
            }
        }
    }
}
static void build_sprites(const style_t *st)
{
    for (int i = 1; i < LABEL_COUNT; ++i) {
        const char text[3] = { (char)('0' + i), '0', '\0' };
        (void)sprite_build(&cache.digits[i], text, &st->digits);
    }
    const font_t *ro = st->face == FACE_RECT ? &glass_readout_font
                       : (st->face == FACE_HUD ? &hud_readout_font : NULL);
    for (int i = 0; i < 16; ++i) {
        sprite_free(&cache.readout[i]);
        if (ro) {
            const char c = READOUT_CHARS[i];
            const char text[3] = { c == '^' ? '\xC2' : c, c == '^' ? '\xB0' : '\0', '\0' };
            (void)sprite_build(&cache.readout[i], text, ro);
            cache.readout_w[i] = text_width(text, ro);
        }
    }
    if (st->word_up) {
        (void)sprite_build(&cache.word_up, st->word_up, &st->words);
        (void)sprite_build(&cache.word_down, st->word_down, &st->words);
    } else {
        sprite_free(&cache.word_up);
        sprite_free(&cache.word_down);
    }
}

static uint32_t style_seed(unsigned style)
{
    return 0x9e3779b9u * (style + 1u);
}

static bool set_alloc(layer_set_t *L)
{
    const size_t n = (size_t)SCREEN * SCREEN;
    L->bg = malloc(n * sizeof(uint16_t));
    L->ov_color = malloc(n * sizeof(uint16_t));
    L->ov_alpha = malloc(n);
    if (!L->bg || !L->ov_color || !L->ov_alpha) {
        free(L->bg);
        free(L->ov_color);
        free(L->ov_alpha);
        L->bg = L->ov_color = NULL;
        L->ov_alpha = NULL;
        return false;
    }
    return true;
}

static void set_build(layer_set_t *L, unsigned style, bool night, bool worn)
{
    const style_t *st = style_get(style);
    const style_palette_t *p = &st->pal[night ? 1 : 0];
    const float wear = style_wear(st, worn);
    const uint32_t seed = style_seed(style);
    const size_t n = (size_t)SCREEN * SCREEN;
    cache.cur = L;
    const int64_t t0 = BUILD_NOW();
    const target_t bg = {
        .pixels = (uint8_t *)L->bg, .stride = SCREEN * sizeof(uint16_t),
        .x0 = 0, .y0 = 0, .x1 = SCREEN, .y1 = SCREEN,
    };
    draw_background(&bg, st, p, wear, seed, true);
    const int64_t t1 = BUILD_NOW();
    memset(L->ov_color, 0, n * sizeof(uint16_t));
    memset(L->ov_alpha, 0, n);
    const target_t layer = {
        .pixels = (uint8_t *)L->ov_color, .stride = SCREEN * sizeof(uint16_t),
        .x0 = 0, .y0 = 0, .x1 = SCREEN, .y1 = SCREEN, .alpha = L->ov_alpha,
    };
    draw_marks(&layer, st, p);
    const int64_t t2 = BUILD_NOW();
    finish_overlay(st, p, night, wear, seed);
    overlay_spans();
#ifdef ESP_PLATFORM
    ESP_LOGD("attitude_render", "baked: background %d ms, marks %d ms, finish %d ms",
             (int)((t1 - t0) / 1000), (int)((t2 - t1) / 1000), (int)((BUILD_NOW() - t2) / 1000));
#else
    (void)t0;
    (void)t1;
    (void)t2;
#endif
    L->style = style;
    L->night = night;
    L->worn = worn;
    L->valid = true;
}

/* Make the caches match the view's style, mode and finish. */
static void cache_ensure(const attitude_view_t *view)
{
    const unsigned style = view->style < ATTITUDE_STYLE_COUNT ? (unsigned)view->style : 0u;
    const bool worn = view->worn && attitude_style_wearable((attitude_style_t)style);
    if (cache.valid && cache.style == style && cache.night == view->night && cache.worn == worn) {
        return;
    }
    if (cache.sprite_style != (int)style) {
        build_sprites(style_get(style));
        cache.sprite_style = (int)style;
    }
    cache.style = style;
    cache.night = view->night;
    cache.worn = worn;
    cache.valid = true;
    ++cache.clock;
    layer_set_t *hit = NULL;
    layer_set_t *victim = NULL;
    for (int i = 0; i < LAYER_SETS; ++i) {
        layer_set_t *L = &cache.sets[i];
        if (L->valid && L->style == style && L->night == view->night && L->worn == worn) {
            hit = L;
            break;
        }
        /* Prefer an empty set, else the least recently used one. */
        if (!victim || (victim->valid && (!L->valid || L->used < victim->used))) {
            victim = L;
        }
    }
    if (!hit) {
        if (!victim->bg && !set_alloc(victim)) {
            /* Fall back to any set that has memory, else draw slowly. */
            victim = NULL;
            for (int i = 0; i < LAYER_SETS && !victim; ++i) {
                if (cache.sets[i].bg) {
                    victim = &cache.sets[i];
                }
            }
            if (!victim) {
                cache.cur = NULL;
                return;
            }
        }
        victim->valid = false;
        set_build(victim, style, view->night, worn);
        hit = victim;
    }
    hit->used = cache.clock;
    cache.cur = hit;
}
uint32_t attitude_render_prepare(const attitude_view_t *view)
{
    if (!view) {
        return 0;
    }
#ifdef ESP_PLATFORM
    const int64_t start = esp_timer_get_time();
    cache_ensure(view);
    return (uint32_t)(esp_timer_get_time() - start);
#else
    cache_ensure(view);
    return 0;
#endif
}

/* ---------- Card: sky, ground and horizon ----------------------------------- */

typedef struct {
    float s, c, pitch_px;
} card_t;

#define FIX_ONE         65536.0f
#define HORIZON_BAND    3.0f
#define HORIZON_STEPS   8       /* Samples per pixel of v. */
#define HORIZON_LUT_N   49      /* 2 * HORIZON_BAND * HORIZON_STEPS + 1 */

static rgb_t card_color(const style_palette_t *p, float horizon_w, float v)
{
    const rgb_t base = mix(p->sky, p->ground, clampf(v + 0.5f, 0.0f, 1.0f));
    const float line = clampf(horizon_w * 0.5f - fabsf(v) + 0.5f, 0.0f, 1.0f);
    return line > 0.0f ? mix(base, p->horizon, line) : base;
}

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
    const int64_t lo = -band;     /* first colour while v <= lo */
    const int64_t hi = band;      /* last colour once v >= hi */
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

typedef struct {
    const style_palette_t *p;
    float horizon_w;
    uint16_t lut[HORIZON_LUT_N];
    uint16_t sky565, ground565;
} card_paint_t;

static void card_paint_init(card_paint_t *cp, const style_palette_t *p, float horizon_w)
{
    cp->p = p;
    cp->horizon_w = horizon_w;
    for (int i = 0; i < HORIZON_LUT_N; ++i) {
        cp->lut[i] = pack565(card_color(p, horizon_w, (float)i / HORIZON_STEPS - HORIZON_BAND));
    }
    cp->sky565 = pack565(p->sky);
    cp->ground565 = pack565(p->ground);
}

/* RGB565 base pass for a round face: fixed-point card inside, cache outside. */
static void draw_base_round_565(const target_t *t, const card_paint_t *cp, const card_t *card,
                                const uint16_t *cache_px)
{
    const float inner2 = (FACE_R - 1.0f) * (FACE_R - 1.0f);
    const float outer2 = (FACE_R + 1.0f) * (FACE_R + 1.0f);
    const int32_t band = (int32_t)(HORIZON_BAND * FIX_ONE);
    const int32_t step = (int32_t)(card->s * FIX_ONE);
    for (int y = t->y0; y < t->y1; ++y) {
        const float fy = (float)y + 0.5f - CY;
        uint16_t *row = (uint16_t *)(void *)pixel_at(t, t->x0, y);
        const uint16_t *case_row = cache_px + (size_t)y * SCREEN;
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
                const int32_t v = (int32_t)((((float)x + 0.5f - CX) * card->s + row_v) * FIX_ONE);
                card_run_565(row + (x - t->x0), run_end - x + 1, v, step, band, cp->lut,
                             cp->sky565, cp->ground565);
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
                row[x - t->x0] = pack565(mix(unpack565(case_row[x]), card_color(cp->p, cp->horizon_w, v),
                                             clampf(FACE_R - r + 0.5f, 0.0f, 1.0f)));
            }
        }
    }
}

/* RGB565 base pass for the EFIS window: rounded rectangle, cache outside. */
static void draw_base_rect_565(const target_t *t, const card_paint_t *cp, const card_t *card,
                               const uint16_t *cache_px)
{
    const int32_t band = (int32_t)(HORIZON_BAND * FIX_ONE);
    const int32_t step = (int32_t)(card->s * FIX_ONE);
    const int w = t->x1 - t->x0;
    for (int y = t->y0; y < t->y1; ++y) {
        uint16_t *row = (uint16_t *)(void *)pixel_at(t, t->x0, y);
        const uint16_t *case_row = cache_px + (size_t)y * SCREEN;
        const float py = (float)y + 0.5f;
        if (py < RECT_Y0 || py > RECT_Y1) {
            memcpy(row, case_row + t->x0, (size_t)w * sizeof(uint16_t));
            continue;
        }
        float dy = 0.0f;
        if (py < RECT_Y0 + RECT_R) {
            dy = RECT_Y0 + RECT_R - py;
        } else if (py > RECT_Y1 - RECT_R) {
            dy = py - (RECT_Y1 - RECT_R);
        }
        const float inset = dy > 0.0f ? RECT_R - sqrtf(fmaxf(0.0f, RECT_R * RECT_R - dy * dy)) : 0.0f;
        const float left = RECT_X0 + inset;
        const float right = RECT_X1 - inset;
        int xs = (int)ceilf(left);              /* first fully covered pixel */
        int xe = (int)floorf(right) - 1;        /* last fully covered pixel */
        const float fy = py - CY;
        const float row_v = fy * card->c - card->pitch_px;
        memcpy(row, case_row + t->x0, (size_t)w * sizeof(uint16_t));
        /* Partially covered edge pixels. */
        const int edges[2] = { xs - 1, xe + 1 };
        const float cover[2] = { (float)xs - left, right - (float)(xe + 1) };
        for (int e = 0; e < 2; ++e) {
            const int x = edges[e];
            if (x >= t->x0 && x < t->x1 && cover[e] > 0.0f) {
                const float v = ((float)x + 0.5f - CX) * card->s + row_v;
                row[x - t->x0] = pack565(mix(unpack565(case_row[x]), card_color(cp->p, cp->horizon_w, v),
                                             clampf(cover[e], 0.0f, 1.0f)));
            }
        }
        if (xs < t->x0) {
            xs = t->x0;
        }
        if (xe > t->x1 - 1) {
            xe = t->x1 - 1;
        }
        if (xs <= xe) {
            const int32_t v = (int32_t)((((float)xs + 0.5f - CX) * card->s + row_v) * FIX_ONE);
            card_run_565(row + (xs - t->x0), xe - xs + 1, v, step, band, cp->lut, cp->sky565,
                         cp->ground565);
        }
    }
}

/* Coverage of the card window at a pixel centre (slow fallback path). */
static float face_coverage(const style_t *st, float px, float py)
{
    if (st->face == FACE_RECT) {
        return clampf(0.5f - sd_rrect(px, py, RECT_X0, RECT_Y0, RECT_X1, RECT_Y1, RECT_R), 0.0f, 1.0f);
    }
    const float dx = px - CX, dy = py - CY;
    return clampf(FACE_R - sqrtf(dx * dx + dy * dy) + 0.5f, 0.0f, 1.0f);
}

/* Slow path without caches (RGB888 surfaces or no memory). */
static void draw_base_slow(const target_t *t, const style_t *st, const card_paint_t *cp,
                           const card_t *card)
{
    for (int y = t->y0; y < t->y1; ++y) {
        const float py = (float)y + 0.5f;
        for (int x = t->x0; x < t->x1; ++x) {
            const float px = (float)x + 0.5f;
            const float cov = face_coverage(st, px, py);
            if (cov > 0.0f) {
                const float v = (px - CX) * card->s + (py - CY) * card->c - card->pitch_px;
                blend(t, x, y, card_color(cp->p, cp->horizon_w, v), cov);
            }
        }
    }
}

/* ---------- Pitch ladders ---------------------------------------------------- */

static void ladder_label(const target_t *t, const frame_t *f, int mag, float u, float v,
                         rgb_t color, float clip)
{
    const int index = mag / 10;
    if (index > 0 && index < LABEL_COUNT) {
        draw_sprite(t, f, &cache.digits[index], u, v, color, clip);
    }
}

static void draw_ladder(const target_t *t, const style_t *st, const style_palette_t *p,
                        const frame_t *f, float pitch_px)
{
    int max_deg = 90;
    float clip = LADDER_CLIP_R;
    switch (st->ladder) {
    case LADDER_SOVIET:
        max_deg = 40;
        break;
    case LADDER_PFD:
        clip = PFD_CLIP_R;
        break;
    case LADDER_HUD:
        clip = HUD_CLIP_R;
        break;
    default:
        break;
    }
    for (int deg = -max_deg; deg <= max_deg; deg += 5) {
        if (deg == 0) {
            continue;
        }
        const float v = pitch_px - (float)deg * PX_PER_DEG;
        /* Lines and labels outside the ladder window are never visible. */
        if (fabsf(v) > clip + 24.0f) {
            continue;
        }
        const int mag = deg < 0 ? -deg : deg;
        const bool major = (mag % 10) == 0;
        const rgb_t color = deg > 0 ? p->ladder_sky : p->ladder_ground;
        switch (st->ladder) {
        case LADDER_CLASSIC: {
            /* Longer lines at larger angles, as on the reference instruments. */
            const int grow = mag < LADDER_GROW_DEG ? mag : LADDER_GROW_DEG;
            const float half = major ? 20.0f + 1.5f * (float)grow : 12.0f;
            const float thick = major ? 2.5f : 2.0f;
            fill_bar(t, f, -half, v - thick * 0.5f, half, v + thick * 0.5f, color, clip);
            if (major) {
                ladder_label(t, f, mag, -(half + 16.0f), v, color, clip);
                ladder_label(t, f, mag, half + 16.0f, v, color, clip);
            }
            break;
        }
        case LADDER_SOVIET: {
            const float half = major ? 34.0f : 16.0f;
            const float thick = major ? 2.4f : 1.8f;
            fill_bar(t, f, -half, v - thick * 0.5f, half, v + thick * 0.5f, color, clip);
            if (major) {
                ladder_label(t, f, mag, half + 15.0f, v, color, clip);
            }
            break;
        }
        case LADDER_PFD: {
            const float half = major ? 30.0f : 12.0f;
            fill_bar(t, f, -half, v - 1.0f, half, v + 1.0f, color, clip);
            if (major) {
                ladder_label(t, f, mag, -(half + 15.0f), v, color, clip);
                ladder_label(t, f, mag, half + 15.0f, v, color, clip);
            }
            break;
        }
        default: {
            if (!major) {
                break;
            }
            const float gap = 16.0f, half = 46.0f;
            const float tick = deg > 0 ? 10.0f : -10.0f;
            for (int side = -1; side <= 1; side += 2) {
                const float s = (float)side;
                if (deg > 0) {
                    fill_bar(t, f, s > 0 ? gap : -half, v - 1.0f, s > 0 ? half : -gap, v + 1.0f, color, clip);
                } else {
                    for (int k = 0; k < 3; ++k) {
                        const float a = gap + (half - gap) * (float)k / 3.0f;
                        const float b = gap + (half - gap) * ((float)k + 0.6f) / 3.0f;
                        fill_bar(t, f, s > 0 ? a : -b, v - 1.0f, s > 0 ? b : -a, v + 1.0f, color, clip);
                    }
                }
                fill_bar(t, f, s * half - 1.0f, fminf(v, v + tick), s * half + 1.0f, fmaxf(v, v + tick),
                         color, clip);
                ladder_label(t, f, mag, s * (half + 15.0f), v, color, clip);
            }
            break;
        }
        }
    }
    if (st->word_up) {
        draw_sprite(t, f, &cache.word_up, 0.0f, pitch_px - 112.0f, p->words_sky, clip);
        draw_sprite(t, f, &cache.word_down, 0.0f, pitch_px + 132.0f, p->words_ground, clip);
    }
}

/* ---------- Moving parts ----------------------------------------------------- */

static void draw_soviet_aircraft(const target_t *t, const style_palette_t *p, float roll_deg)
{
    /* The aircraft silhouette (rear view) banks with the aircraft; the
     * horizon only moves in pitch, as on Soviet AGB-type instruments. */
    const frame_t f = make_frame(CX, CY, -roll_deg);
    static const float wing_l[8] = { -118, -2, -16, 4, -16, 11, -118, 4 };
    static const float wing_r[8] = { 118, -2, 118, 4, 16, 11, 16, 4 };
    static const float tail[8] = { -38, -12, 38, -12, 38, -8, -38, -8 };
    static const float fin[8] = { -3, -9, 3, -9, 2, -40, -2, -40 };
    static const float index[6] = { 0, -175, -9, -159, 9, -159 };
    fill_poly_frame(t, &f, wing_l, 4, p->aircraft, NO_CLIP);
    fill_poly_frame(t, &f, wing_r, 4, p->aircraft, NO_CLIP);
    fill_poly_frame(t, &f, tail, 4, p->aircraft, NO_CLIP);
    fill_poly_frame(t, &f, fin, 4, p->aircraft, NO_CLIP);
    fill_circle(t, to_screen(&f, 0.0f, 5.0f), 14.5f, p->aircraft, 1.0f);
    fill_circle(t, to_screen(&f, 0.0f, 6.0f), 5.0f, RGBC(0x141414), 1.0f);
    fill_poly_frame(t, &f, index, 3, p->pointer, FACE_CLIP);
}

/* Readout text from pre-rendered character sprites (the frame is in the background). */
static void draw_readout(const target_t *t, float cx, float cy, const char *text, const font_t *font,
                         rgb_t color)
{
    int idx[12];
    int n = 0;
    for (const char *c = text; *c && n < 12; ++c) {
        char ch = *c;
        if ((unsigned char)ch == 0xC2 && (unsigned char)c[1] == 0xB0) {
            ch = '^';
            ++c;
        }
        const char *pos = strchr(READOUT_CHARS, ch);
        if (pos && ch) {
            idx[n++] = (int)(pos - READOUT_CHARS);
        }
    }
    if (cy + 20.0f < (float)t->y0 || cy - 20.0f > (float)t->y1 || n == 0) {
        return;
    }
    const float gap = 0.22f * font->h * font->aspect;
    float total = gap * (float)(n - 1);
    for (int i = 0; i < n; ++i) {
        total += cache.readout_w[idx[i]];
    }
    const frame_t f = make_frame(0.0f, 0.0f, 0.0f);
    float u = cx - total * 0.5f;
    for (int i = 0; i < n; ++i) {
        const float w = cache.readout_w[idx[i]];
        draw_sprite(t, &f, &cache.readout[idx[i]], u + w * 0.5f, cy, color, NO_CLIP);
        u += w + gap;
    }
}

static void draw_glass_dynamic(const target_t *t, const style_palette_t *p, const attitude_view_t *v)
{
    const frame_t f = make_frame(CX, CY, v->roll_deg);
    static const float pointer[6] = { 0, -168, -10, -152, 10, -152 };
    fill_poly_frame(t, &f, pointer, 3, p->marks, NO_CLIP);
    const float sx = clampf(v->slip, -1.0f, 1.0f) * 14.0f;
    fill_bar(t, &f, sx - 12.0f, -148.0f, sx + 12.0f, -143.0f, p->marks, NO_CLIP);
    char text[16];
    const int roll = (int)lroundf(fabsf(v->roll_deg));
    snprintf(text, sizeof(text), "%02d\xC2\xB0%s", roll > 99 ? 99 : roll,
             roll == 0 ? "" : (v->roll_deg > 0.0f ? "R" : "L"));
    draw_readout(t, 96.0f, READOUT_Y, text, &glass_readout_font, p->marks);
    snprintf(text, sizeof(text), "%+.1f\xC2\xB0", (double)clampf(v->pitch_deg, -99.9f, 99.9f));
    draw_readout(t, 384.0f, READOUT_Y, text, &glass_readout_font, p->marks);
}

static void draw_hud_dynamic(const target_t *t, const style_palette_t *p, const attitude_view_t *v)
{
    const rgb_t g = p->marks;
    const frame_t f = make_frame(CX, CY, -v->roll_deg);
    const pt_t tip = to_screen(&f, 0.0f, 182.0f);
    const pt_t a = to_screen(&f, -8.0f, 170.0f);
    const pt_t b = to_screen(&f, 8.0f, 170.0f);
    stroke_segment(t, tip, a, 2.0f, g, NO_CLIP);
    stroke_segment(t, a, b, 2.0f, g, NO_CLIP);
    stroke_segment(t, b, tip, 2.0f, g, NO_CLIP);
    char text[16];
    const int roll = (int)lroundf(clampf(v->roll_deg, -99.0f, 99.0f));
    snprintf(text, sizeof(text), "%+03d", roll);
    draw_readout(t, 74.0f, CY, text, &hud_readout_font, g);
    snprintf(text, sizeof(text), "%+.1f", (double)clampf(v->pitch_deg, -99.9f, 99.9f));
    draw_readout(t, 406.0f, CY, text, &hud_readout_font, g);
}

static void draw_ball(const target_t *t, const style_palette_t *p, float slip)
{
    fill_circle(t, tube_point(clampf(slip, -1.0f, 1.0f) * BALL_MAX_RAD, TUBE_R), BALL_R, p->ball, 1.0f);
}

/* Clip a convex polygon in frame coordinates to u in [0, umax]. */
static int clip_u(const float *in, int n, float umax, float *out)
{
    float tmp[16];
    int m = 0;
    for (int pass = 0; pass < 2; ++pass) {
        const float *src = pass == 0 ? in : tmp;
        float *dst = pass == 0 ? tmp : out;
        const int count = pass == 0 ? n : m;
        int k = 0;
        for (int i = 0; i < count; ++i) {
            const float *a = &src[2 * i];
            const float *b = &src[2 * ((i + 1) % count)];
            const float da = pass == 0 ? a[0] : umax - a[0];
            const float db = pass == 0 ? b[0] : umax - b[0];
            if (da >= 0.0f && k < 8) {
                dst[2 * k] = a[0];
                dst[2 * k + 1] = a[1];
                ++k;
            }
            if ((da >= 0.0f) != (db >= 0.0f) && k < 8) {
                const float s = da / (da - db);
                dst[2 * k] = a[0] + (b[0] - a[0]) * s;
                dst[2 * k + 1] = a[1] + (b[1] - a[1]) * s;
                ++k;
            }
        }
        m = k;
    }
    return m;
}

static void draw_striped_flag(const target_t *t, const frame_t *f, bool text)
{
    const float w = 90.0f, h = 30.0f;
    fill_bar(t, f, 0.0f, 0.0f, w, h, flag_red, FACE_CLIP);
    const rgb_t stripe = RGB(0xf0f0eb);
    for (int i = -3; i < 12; ++i) {
        const float x = (float)i * 14.0f;
        const float quad[8] = { x, 0.0f, x + 7.0f, 0.0f, x - 8.0f, h, x - 15.0f, h };
        float clipped[16];
        const int n = clip_u(quad, 4, w, clipped);
        if (n >= 3) {
            fill_poly_frame(t, f, clipped, n, stripe, FACE_CLIP);
        }
    }
    if (text) {
        fill_bar(t, f, 22.0f, 6.0f, 68.0f, 24.0f, flag_red, FACE_CLIP);
        const font_t font = { 12.0f, 2.4f, 0.85f };
        draw_text(t, f, "OFF", 45.0f, 15.0f, &font, white, FACE_CLIP);
    }
}

static void draw_flag(const target_t *t, const style_t *st, const style_palette_t *p)
{
    switch (st->flag) {
    case FLAG_GYRO: {
        const frame_t f = make_frame(70.0f, 270.0f, 18.0f);
        fill_bar(t, &f, 0.0f, 0.0f, 74.0f, 30.0f, flag_red, FACE_CLIP);
        const font_t font = { 16.0f, 2.6f, 1.0f };
        draw_text(t, &f, "GYRO", 37.0f, 15.0f, &font, white, FACE_CLIP);
        break;
    }
    case FLAG_OFF: {
        const frame_t f = make_frame(86.0f, 150.0f, 25.0f);
        draw_striped_flag(t, &f, true);
        break;
    }
    case FLAG_STRIPES: {
        const frame_t f = make_frame(70.0f, 268.0f, 18.0f);
        draw_striped_flag(t, &f, false);
        break;
    }
    case FLAG_ALIGN_BOX: {
        const font_t font = { 15.0f, 2.4f, 0.9f };
        fill_rrect(t, CX - 72.0f, 296.0f, CX + 72.0f, 326.0f, 3.0f, p->accent, 1.0f);
        draw_label(t, "ATT ALIGN", CX, 311.0f, 0, &font, black);
        break;
    }
    default: {
        const font_t font = { 15.0f, 2.2f, 0.85f };
        stroke_rrect(t, CX - 70.0f, 120.0f, CX + 70.0f, 148.0f, 0.0f, 2.0f, p->marks);
        draw_label(t, "ATT ALIGN", CX, 134.0f, 0, &font, p->marks);
        break;
    }
    }
}

/* ---------- Overlay composite ------------------------------------------------ */

static void composite_overlay(const target_t *t)
{
    const layer_set_t *L = cache.cur;
    for (int y = t->y0; y < t->y1; ++y) {
        uint16_t *row = (uint16_t *)(void *)pixel_at(t, t->x0, y) - t->x0;
        for (uint32_t s = L->span_first[y]; s < L->span_first[y + 1]; ++s) {
            const ov_span_t *sp = &L->spans[s];
            int x0 = sp->x0;
            int x1 = sp->x0 + sp->n;
            if (x1 <= t->x0 || x0 >= t->x1) {
                continue;
            }
            const uint32_t *px = L->span_px + sp->off - sp->x0;
            if (x0 < t->x0) {
                x0 = t->x0;
            }
            if (x1 > t->x1) {
                x1 = t->x1;
            }
            for (int x = x0; x < x1; ++x) {
                const uint32_t v = px[x];
                const uint32_t a = v >> 16;
                if (a == 255u) {
                    row[x] = (uint16_t)v;
                } else if (a != 0u) {
                    row[x] = blend565(row[x], (uint16_t)v, (int)((a * 257u) >> 8));
                }
            }
        }
    }
}
/* ---------- Frame ------------------------------------------------------------ */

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
    if (view->settings) {
        settings_render(&t, view);
        return;
    }
    cache_ensure(view);
    const style_t *st = style_get(cache.style);
    const style_palette_t *p = &st->pal[cache.night ? 1 : 0];
    const bool fast = !t.rgb888 && cache.cur && cache.cur->spans;
    /* The card turns counter-clockwise in a right bank and drops when nose up. */
    const frame_t card_frame = make_frame(CX, CY, st->card_rolls ? view->roll_deg : 0.0f);
    const card_t card = {
        .s = card_frame.s,
        .c = card_frame.c,
        .pitch_px = view->pitch_deg * PX_PER_DEG,
    };
    card_paint_t cp;
    card_paint_init(&cp, p, st->horizon_w);
    PROF_MARK(0);
    if (fast && st->face == FACE_RECT) {
        draw_base_rect_565(&t, &cp, &card, cache.cur->bg);
    } else if (fast) {
        draw_base_round_565(&t, &cp, &card, cache.cur->bg);
    } else {
        draw_background(&t, st, p, 0.0f, style_seed(cache.style), false);
        draw_base_slow(&t, st, &cp, &card);
    }
    PROF_MARK(1);
    draw_ladder(&t, st, p, &card_frame, card.pitch_px);
    PROF_MARK(2);
    if (st->sky_pointer) {
        static const float pointer[6] = { 0.0f, -186.0f, -11.0f, -166.0f, 11.0f, -166.0f };
        fill_poly_frame(&t, &card_frame, pointer, 3, p->pointer, FACE_CLIP);
    }
    PROF_MARK(3);
    if (fast) {
        composite_overlay(&t);
    } else {
        draw_marks(&t, st, p);
    }
    PROF_MARK(4);
    if (!st->card_rolls) {
        draw_soviet_aircraft(&t, p, view->roll_deg);
    }
    if (st->face == FACE_RECT) {
        draw_glass_dynamic(&t, p, view);
    } else if (st->face == FACE_HUD) {
        draw_hud_dynamic(&t, p, view);
    }
    if (st->tube) {
        draw_ball(&t, p, view->slip);
    }
    if (view->gyro_flag) {
        draw_flag(&t, st, p);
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
