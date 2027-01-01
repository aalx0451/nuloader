#pragma once

#include <stdint.h>

typedef struct {
    uint32_t panel_id;
    uint32_t default_color;
    uint32_t backlight_cal;
    uint32_t dot_pitch;
    uint8_t raw_panel_id[15];
    bool valid;
} display_panel_info_t;

void display_init();
void display_init_with_work(void (*idle_work)());
void display_quiesce();
void display_clear(uint32_t argb);
void display_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t argb);
typedef bool (*display_read_fn_t)(void *ctx, void *buf, uint32_t len, uint32_t *out_read);

bool display_draw_splash(display_read_fn_t read_fn,
                         void *ctx,
                         uint32_t file_size,
                         uint32_t bg,
                         int32_t rotate_deg);
bool display_get_panel_info(display_panel_info_t *out);
