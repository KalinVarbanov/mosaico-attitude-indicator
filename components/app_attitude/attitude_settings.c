// SPDX-License-Identifier: Apache-2.0
/* INSTRUMENT SETUP placard: style tiles, DAY/NIGHT and NEW/USED toggle
 * switches, SET LEVEL and the PUSH TO EXIT knob. Themed by the current style. */
#include "attitude_draw.h"
#include "attitude_style.h"

#define PLATE_X0        26.0f
#define PLATE_Y0        26.0f
#define PLATE_X1        454.0f
#define PLATE_Y1        454.0f
#define TILE_X0         70.0f
#define TILE_Y0         112.0f
#define TILE_W          166.0f
#define TILE_H          52.0f
#define TILE_DX         174.0f
#define TILE_DY         62.0f
#define TOGGLE_Y        334.0f
#define LIGHT_X         150.0f
#define FINISH_X        340.0f
#define LEVEL_X0        70.0f
#define LEVEL_Y0        376.0f
#define LEVEL_X1        236.0f
#define LEVEL_Y1        416.0f
#define EXIT_X          410.0f
#define EXIT_Y          410.0f
#define EXIT_R          34.0f

static const rgb_t black = RGB(0x000000);

static void tile_origin(unsigned i, float *x0, float *y0)
{
    *x0 = TILE_X0 + (float)(i % 2u) * TILE_DX;
    *y0 = TILE_Y0 + (float)(i / 2u) * TILE_DY;
}

attitude_hit_t settings_hit(const attitude_view_t *view, int x, int y)
{
    const float px = (float)x;
    const float py = (float)y;
    for (unsigned i = 0; i < ATTITUDE_STYLE_COUNT; ++i) {
        float x0, y0;
        tile_origin(i, &x0, &y0);
        if (px >= x0 - 3.0f && px <= x0 + TILE_W + 3.0f && py >= y0 - 4.0f && py <= y0 + TILE_H + 4.0f) {
            return (attitude_hit_t)(ATTITUDE_HIT_STYLE_FIRST + i);
        }
    }
    if (py >= TOGGLE_Y - 34.0f && py <= TOGGLE_Y + 24.0f) {
        if (px >= 62.0f && px <= 244.0f) {
            return ATTITUDE_HIT_DAY_NIGHT;
        }
        if (px >= 252.0f && px <= 428.0f) {
            return attitude_style_wearable(view->style) ? ATTITUDE_HIT_WEAR : ATTITUDE_HIT_NONE;
        }
    }
    if (px >= LEVEL_X0 - 4.0f && px <= LEVEL_X1 + 4.0f && py >= LEVEL_Y0 - 4.0f && py <= LEVEL_Y1 + 4.0f) {
        return ATTITUDE_HIT_LEVEL;
    }
    const float dx = px - EXIT_X, dy = py - EXIT_Y;
    if (dx * dx + dy * dy < (EXIT_R + 14.0f) * (EXIT_R + 14.0f)) {
        return ATTITUDE_HIT_EXIT;
    }
    return ATTITUDE_HIT_NONE;
}

/* Miniature of each style for its tile (day colours). */
static void draw_thumb(const target_t *t, unsigned style, float cx, float cy)
{
    const style_t *st = style_get(style);
    const style_palette_t *p = &st->pal[0];
    const float radius = 20.0f;
    const float roll = st->card_rolls ? 15.0f * DEG_TO_RAD : 0.0f;
    const float s = sinf(roll), c = cosf(roll);
    int x0, y0, x1, y1;
    if (!clip_box(t, cx - radius, cy - radius, cx + radius, cy + radius, &x0, &y0, &x1, &y1)) {
        return;
    }
    const rgb_t ring = st->face == FACE_ROUND ? shade(p->bezel, 2.2f) : RGBC(0x050505);
    for (int y = y0; y < y1; ++y) {
        const float dy = (float)y + 0.5f - cy;
        for (int x = x0; x < x1; ++x) {
            const float dx = (float)x + 0.5f - cx;
            float cov;
            float inner;
            if (st->face == FACE_RECT) {
                cov = clampf(0.5f - sd_rrect(dx, dy, -19.0f, -19.0f, 19.0f, 19.0f, 5.0f), 0.0f, 1.0f);
                inner = clampf(0.5f - sd_rrect(dx, dy, -16.0f, -16.0f, 16.0f, 16.0f, 3.0f), 0.0f, 1.0f);
            } else {
                const float d = sqrtf(dx * dx + dy * dy);
                cov = clampf(radius - d + 0.5f, 0.0f, 1.0f);
                inner = clampf(16.0f - d + 0.5f, 0.0f, 1.0f);
            }
            if (cov <= 0.0f) {
                continue;
            }
            const float v = dx * s + dy * c - 2.0f;
            rgb_t card = mix(p->sky, p->ground, clampf(v + 0.5f, 0.0f, 1.0f));
            card = mix(card, p->horizon, clampf(0.9f - fabsf(v) + 0.5f, 0.0f, 1.0f));
            blend(t, x, y, mix(ring, card, inner), cov);
        }
    }
    const rgb_t ac = p->aircraft;
    if (st->face == FACE_HUD) {
        stroke_circle(t, (pt_t) { cx, cy + 4.0f }, 3.0f, 1.2f, ac);
        stroke_segment(t, (pt_t) { cx - 10.0f, cy + 4.0f }, (pt_t) { cx - 3.0f, cy + 4.0f }, 1.2f, ac, NO_CLIP);
        stroke_segment(t, (pt_t) { cx + 3.0f, cy + 4.0f }, (pt_t) { cx + 10.0f, cy + 4.0f }, 1.2f, ac, NO_CLIP);
    } else if (!st->card_rolls) {
        const float a = -15.0f * DEG_TO_RAD;
        const float ca = cosf(a), sa = sinf(a);
        stroke_segment(t, (pt_t) { cx - 11.0f * ca, cy + 11.0f * sa }, (pt_t) { cx + 11.0f * ca, cy - 11.0f * sa },
                       2.0f, ac, NO_CLIP);
        fill_circle(t, (pt_t) { cx, cy }, 2.5f, ac, 1.0f);
    } else {
        stroke_segment(t, (pt_t) { cx - 11.0f, cy }, (pt_t) { cx - 3.0f, cy }, 2.0f, ac, NO_CLIP);
        stroke_segment(t, (pt_t) { cx + 3.0f, cy }, (pt_t) { cx + 11.0f, cy }, 2.0f, ac, NO_CLIP);
        fill_circle(t, (pt_t) { cx, cy }, 1.6f, ac, 1.0f);
    }
}

/* Aircraft bat-handle toggle switch, handle left or right. */
static void draw_toggle(const target_t *t, float x, float y, bool right, rgb_t plate, bool enabled)
{
    const float k = enabled ? 1.0f : 0.35f;
    const rgb_t body = mix(plate, RGBC(0x18191b), k);
    const rgb_t nut = mix(plate, RGBC(0x4a4c4f), k);
    const rgb_t handle = mix(plate, RGBC(0xcdced0), k);
    const rgb_t tip = mix(plate, RGBC(0xe6e7e9), k);
    fill_circle(t, (pt_t) { x + 1.0f, y + 2.0f }, 19.0f, black, 0.5f);
    fill_circle(t, (pt_t) { x, y }, 18.0f, body, 1.0f);
    stroke_circle(t, (pt_t) { x, y }, 17.5f, 1.5f, black);
    fill_circle(t, (pt_t) { x, y }, 10.0f, nut, 1.0f);
    const float dx = right ? 22.0f : -22.0f;
    stroke_segment(t, (pt_t) { x, y }, (pt_t) { x + dx, y - 6.0f }, 7.0f, handle, NO_CLIP);
    fill_circle(t, (pt_t) { x + dx, y - 6.0f }, 6.0f, tip, 1.0f);
}

void settings_render(const target_t *t, const attitude_view_t *view)
{
    const style_t *st = style_get(view->style);
    const style_palette_t *p = &st->pal[view->night ? 1 : 0];
    const bool analog = st->face == FACE_ROUND;
    const rgb_t text = p->knob_text;
    const rgb_t plate = st->case_kind == CASE_BOX ? p->box
                        : (analog ? shade(p->bezel, 1.5f) : RGBC(0x0a0a0a));
    const rgb_t dim = mix(plate, text, 0.55f);
    const rgb_t faint = mix(plate, text, 0.25f);
    const rgb_t well = shade(plate, 0.5f);

    /* Panel, then the screwed-on placard. */
    for (int y = t->y0; y < t->y1; ++y) {
        for (int x = t->x0; x < t->x1; ++x) {
            put(t, x, y, p->panel);
        }
    }
    fill_rrect(t, PLATE_X0 + 3.0f, PLATE_Y0 + 5.0f, PLATE_X1 + 3.0f, PLATE_Y1 + 5.0f, 40.0f, black, 0.5f);
    fill_rrect(t, PLATE_X0, PLATE_Y0, PLATE_X1, PLATE_Y1, 40.0f, plate, 1.0f);
    stroke_rrect(t, PLATE_X0 + 1.0f, PLATE_Y0 + 1.0f, PLATE_X1 - 1.0f, PLATE_Y1 - 1.0f, 39.0f, 1.5f,
                 analog ? shade(plate, 1.7f) : faint);
    if (st->screws != SCREW_NONE) {
        part_screw(t, 52.0f, 52.0f, 10.0f, p->screw, st->screws, 31u);
        part_screw(t, 428.0f, 52.0f, 10.0f, p->screw, st->screws, 32u);
        part_screw(t, 52.0f, 428.0f, 10.0f, p->screw, st->screws, 33u);
    }

    const font_t title = { 17.0f, 2.3f, 0.85f };
    const font_t label = { 13.0f, 2.0f, 0.85f };
    const font_t small = { 10.0f, 1.6f, 0.85f };
    draw_label(t, "INSTRUMENT SETUP", 240.0f, 64.0f, 0, &title, text);
    stroke_segment(t, (pt_t) { 110.0f, 82.0f }, (pt_t) { 370.0f, 82.0f }, 1.0f, faint, NO_CLIP);
    draw_label(t, "STYLE", 72.0f, 100.0f, -1, &small, dim);

    for (unsigned i = 0; i < ATTITUDE_STYLE_COUNT; ++i) {
        float x0, y0;
        tile_origin(i, &x0, &y0);
        const bool on = i == (unsigned)view->style;
        fill_rrect(t, x0, y0, x0 + TILE_W, y0 + TILE_H, 6.0f, on ? mix(plate, text, 0.14f) : well, 1.0f);
        stroke_rrect(t, x0, y0, x0 + TILE_W, y0 + TILE_H, 6.0f, on ? 2.0f : 1.0f, on ? text : faint);
        draw_thumb(t, i, x0 + 26.0f, y0 + 26.0f);
        draw_label(t, style_get(i)->name, x0 + 54.0f, y0 + 26.0f, -1, &label, text);
        const pt_t lamp = { x0 + 152.0f, y0 + 26.0f };
        fill_circle(t, lamp, 5.5f, black, 1.0f);
        fill_circle(t, lamp, 4.5f, on ? p->accent : RGBC(0x262626), 1.0f);
        if (on) {
            fill_circle(t, (pt_t) { lamp.x - 1.5f, lamp.y - 1.5f }, 1.6f, RGBC(0xffffff), 0.6f);
        }
    }

    const bool wearable = st->wear_used > 0.0f;
    draw_label(t, "LIGHTING", LIGHT_X, TOGGLE_Y - 30.0f, 0, &small, dim);
    draw_label(t, "DAY", LIGHT_X - 62.0f, TOGGLE_Y, 0, &label, view->night ? dim : text);
    draw_toggle(t, LIGHT_X, TOGGLE_Y, view->night, plate, true);
    draw_label(t, "NIGHT", LIGHT_X + 66.0f, TOGGLE_Y, 0, &label, view->night ? text : dim);
    draw_label(t, "FINISH", FINISH_X, TOGGLE_Y - 30.0f, 0, &small, wearable ? dim : faint);
    draw_label(t, "NEW", FINISH_X - 60.0f, TOGGLE_Y, 0, &label,
               !wearable ? faint : (view->worn ? dim : text));
    draw_toggle(t, FINISH_X, TOGGLE_Y, wearable && view->worn, plate, wearable);
    draw_label(t, "USED", FINISH_X + 64.0f, TOGGLE_Y, 0, &label,
               !wearable ? faint : (view->worn ? text : dim));

    fill_rrect(t, LEVEL_X0, LEVEL_Y0, LEVEL_X1, LEVEL_Y1, 6.0f, well, 1.0f);
    stroke_rrect(t, LEVEL_X0, LEVEL_Y0, LEVEL_X1, LEVEL_Y1, 6.0f, 1.0f, faint);
    draw_label(t, "SET LEVEL", (LEVEL_X0 + LEVEL_X1) * 0.5f, (LEVEL_Y0 + LEVEL_Y1) * 0.5f, 0, &label, text);

    static const char *const exit_label[3] = { "PUSH", "TO", "EXIT" };
    const font_t knob_font = { 8.0f, 1.4f, 0.85f };
    const rgb_t knob = analog ? p->knob : RGBC(0x1c1c1e);
    part_knob(t, EXIT_X, EXIT_Y, EXIT_R, knob, text, exit_label, &knob_font);
}
