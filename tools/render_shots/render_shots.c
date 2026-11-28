// SPDX-License-Identifier: Apache-2.0
/* Host tool: render the instrument with the device renderer into PPM files
 * for documentation and store listings. Usage: render_shots <output-dir> */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "attitude_render.h"

#define SIZE ATTITUDE_SCREEN_SIZE

typedef struct {
    const char *name;
    attitude_view_t view;
} shot_t;

static const shot_t shots[] = {
    { "standard_level", { 0.0f, 2.0f, 0.0f, false, ATTITUDE_THEME_STANDARD } },
    { "standard_right_turn", { 25.0f, 5.0f, 0.25f, false, ATTITUDE_THEME_STANDARD } },
    { "standard_startup", { 18.0f, -7.0f, 0.0f, true, ATTITUDE_THEME_STANDARD } },
    { "night_level", { 0.0f, 2.0f, 0.0f, false, ATTITUDE_THEME_NIGHT } },
    { "night_left_climb", { -30.0f, 12.0f, -0.35f, false, ATTITUDE_THEME_NIGHT } },
    { "night_steep_bank", { 52.0f, -4.0f, 0.6f, false, ATTITUDE_THEME_NIGHT } },
};

static int write_ppm(const char *path, const uint16_t *px)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        return -1;
    }
    fprintf(f, "P6\n%d %d\n255\n", SIZE, SIZE);
    for (int i = 0; i < SIZE * SIZE; ++i) {
        const uint16_t v = px[i];
        const uint8_t r = (uint8_t)((v >> 11) & 0x1f), g = (uint8_t)((v >> 5) & 0x3f), b = (uint8_t)(v & 0x1f);
        const uint8_t rgb[3] = {
            (uint8_t)((r << 3) | (r >> 2)), (uint8_t)((g << 2) | (g >> 4)), (uint8_t)((b << 3) | (b >> 2)),
        };
        fwrite(rgb, 1, 3, f);
    }
    return fclose(f);
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: %s <output-dir>\n", argv[0]);
        return 2;
    }
    uint16_t *px = calloc((size_t)SIZE * SIZE, sizeof(uint16_t));
    if (!px) {
        return 1;
    }
    for (size_t i = 0; i < sizeof(shots) / sizeof(shots[0]); ++i) {
        const esp_gsp_canvas_surface_t surface = {
            .pixels = px,
            .stride_bytes = SIZE * sizeof(uint16_t),
            .x = 0, .y = 0, .width = SIZE, .height = SIZE,
            .pixel_format = ESP_GSP_CANVAS_PIXEL_RGB565,
        };
        attitude_render(&shots[i].view, &surface);
        char path[512];
        snprintf(path, sizeof(path), "%s/%s.ppm", argv[1], shots[i].name);
        if (write_ppm(path, px) != 0) {
            fprintf(stderr, "cannot write %s\n", path);
            free(px);
            return 1;
        }
        printf("%s\n", path);
    }
    free(px);
    return 0;
}
