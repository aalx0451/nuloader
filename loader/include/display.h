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

void display_init(void);
void display_quiesce(void);
void display_clear(uint32_t argb);
void display_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t argb);
bool display_get_panel_info(display_panel_info_t *out);
