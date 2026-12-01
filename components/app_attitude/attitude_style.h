// SPDX-License-Identifier: Apache-2.0
/* Private style table: what differs between the six instrument styles. */
#pragma once

#include "attitude_draw.h"

typedef enum {
    FACE_ROUND = 0,     /* Round card behind a bezel. */
    FACE_RECT,          /* Rectangular EFIS attitude window. */
    FACE_HUD,           /* Symbology on a plain background. */
} face_kind_t;

typedef enum {
    LADDER_CLASSIC = 0, /* Widening lines, numbers both sides. */
    LADDER_SOVIET,      /* Short scale to 40, numbers on the right. */
    LADDER_PFD,         /* Fixed-width lines, numbers both sides. */
    LADDER_HUD,         /* Split brackets, dashed below the horizon. */
} ladder_kind_t;

typedef enum {
    FLAG_GYRO = 0,      /* Red flag with GYRO. */
    FLAG_OFF,           /* Striped flag with OFF. */
    FLAG_STRIPES,       /* Striped flag, no text. */
    FLAG_ALIGN_BOX,     /* Amber ATT ALIGN box. */
    FLAG_ALIGN_HUD,     /* Outlined ATT ALIGN. */
} flag_kind_t;

typedef enum {
    CASE_PLAIN = 0,     /* Panel only. */
    CASE_BOX,           /* Square instrument case on the panel. */
    CASE_OUTLINE,       /* Panel with a moulded outline. */
} case_kind_t;

typedef enum {
    SCREW_SLOT = 0,
    SCREW_PHILLIPS,
    SCREW_NONE,
} screw_kind_t;

typedef struct {
    rgb_t sky, ground, horizon, ladder_sky, ladder_ground, words_sky, words_ground;
    rgb_t marks, pointer, aircraft, ball, tube, tube_line, label, accent;
    rgb_t panel, box, bezel, screw, knob, knob_text, metal;
} style_palette_t;

typedef struct {
    const char *name;
    face_kind_t face;
    ladder_kind_t ladder;
    flag_kind_t flag;
    case_kind_t case_kind;
    screw_kind_t screws;
    bool card_rolls;        /* false: horizon only pitches, aircraft banks. */
    bool sky_pointer;
    bool knurled_bezel;
    bool glide_dots;
    bool stand;
    bool tube;
    bool glow_day;
    bool glow_night;
    const char *word_up;
    const char *word_down;
    const char *knob_label[3];  /* NULL: arrow. */
    float horizon_w;
    float sphere;           /* Rim shading strength. */
    float glass;            /* Cover glass reflection strength (0: no glass). */
    float wear_used;        /* Wear amount of the USED finish (0: not wearable). */
    float bezel_out, bezel_in;
    float knob_r;
    float screw_r, screw_inset;
    font_t digits, words, small;
    style_palette_t pal[2]; /* Day, night. */
} style_t;

const style_t *style_get(unsigned style);

/* Shared hardware parts (attitude_render.c). */
void part_screw(const target_t *t, float x, float y, float r, rgb_t color, screw_kind_t kind,
                uint32_t seed);
void part_knob(const target_t *t, float x, float y, float r, rgb_t color, rgb_t text,
               const char *const labels[3], const font_t *font);

/* Setup placard (attitude_settings.c). */
void settings_render(const target_t *t, const attitude_view_t *view);
attitude_hit_t settings_hit(const attitude_view_t *view, int x, int y);
