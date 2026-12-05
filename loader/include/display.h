#pragma once

#include <stdint.h>

void display_init(void);
void display_quiesce(void);
void display_clear(uint32_t argb);
void display_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t argb);
