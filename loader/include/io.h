#pragma once

#include <stdarg.h>
#include <stdint.h>

typedef enum {
    BTN_POWER = 0,
    BTN_VOL_UP,
    BTN_VOL_DOWN,
} btn_id_t;

constexpr uint32_t BTN_MASK_POWER = (1u << 0);
constexpr uint32_t BTN_MASK_VOL_UP = (1u << 1);
constexpr uint32_t BTN_MASK_VOL_DOWN = (1u << 2);

void io_init(void);
void io_set_backlight(bool on, uint16_t level);
[[noreturn]] void io_reboot(void);

void putc(char ch);
int puts(const char *s);
__attribute__((format(printf, 1, 0))) int vprintf(const char *fmt, va_list ap);
__attribute__((format(printf, 1, 2))) int printf(const char *fmt, ...);

bool btn_pressed(btn_id_t btn);
uint32_t btn_mask(void);
void btn_wait_release(btn_id_t btn);
btn_id_t btn_wait_press(void);
