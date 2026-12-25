#pragma once

#include <stdint.h>

void acon_init(uint32_t fg, uint32_t bg);
void acon_init_noclear(uint32_t fg, uint32_t bg);
void acon_clear();
void acon_clear_line(uint32_t row0);
void acon_reset();
void acon_set_colors(uint32_t fg, uint32_t bg);
void acon_set_cursor(uint32_t row0, uint32_t col0);
void acon_flush();
void acon_putc_raw(char ch);
void acon_putc(char ch);
void acon_puts(const char *s);
