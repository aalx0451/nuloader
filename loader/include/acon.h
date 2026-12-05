#pragma once

#include <stdint.h>

void acon_init(uint32_t fg, uint32_t bg);
void acon_clear(void);
void acon_reset(void);
void acon_putc(char ch);
void acon_puts(const char *s);
