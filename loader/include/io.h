#pragma once

#ifndef NUDFU
# include <fs.h>
#endif

#include <stdarg.h>
#include <stdint.h>

typedef enum : uint32_t {
    BTN_POWER = 0u,
    BTN_VOL_UP = 1u,
    BTN_VOL_DOWN = 2u,
} btn_id_t;

constexpr uint32_t BTN_MASK_POWER = (1u << 0);
constexpr uint32_t BTN_MASK_VOL_UP = (1u << 1);
constexpr uint32_t BTN_MASK_VOL_DOWN = (1u << 2);
constexpr uint16_t IO_BL_LEVEL_MAX = 0x07ffu;

// platform
void io_init();
void io_init_with_work(void (*idle_work)());
void io_set_backlight(bool on, uint16_t level);
bool io_backlight_on();
uint16_t io_backlight_level();
[[noreturn]] void io_reboot();

// console
void io_clear();
void io_clear_line(uint32_t row0);
void io_console_reset();
void io_set_color(uint32_t fg, uint32_t bg);
void io_set_cursor(uint32_t row0, uint32_t col0);
void io_flush();
void putc_raw(char ch);
void putc(char ch);
int puts(const char *s);
[[gnu::format(printf, 1, 0)]] int vprintf(const char *fmt, va_list ap);
[[gnu::format(printf, 1, 2)]] int printf(const char *fmt, ...);
void io_hexdump(const void *data, uint32_t len, uint64_t base_addr);

// timing
uint64_t io_ticks();
uint64_t io_uptime_us();
uint64_t io_uptime_ms();
void io_delay_us(uint32_t us);
void io_delay_ms(uint32_t ms);

// buttons
bool btn_pressed(btn_id_t btn);
uint32_t btn_mask();
void btn_wait_release(btn_id_t btn);
btn_id_t btn_wait_press();
btn_id_t io_btn_wait_click();
bool io_btn_wait_press_timeout(uint32_t timeout_ms, btn_id_t *out_btn);

#ifndef NUDFU
// filesystem
bool io_fs_init();
bool io_fs_ready();
bool io_fs_info(fs_info_t *out);
bool io_fs_stat(const char *path, fs_stat_t *out);
bool io_fs_lstat(const char *path, fs_stat_t *out);
bool io_fs_exists(const char *path);
bool io_fs_is_file(const char *path);
bool io_fs_is_dir(const char *path);
bool io_fs_file_size(const char *path, uint64_t *out_size);
bool io_fs_readlink(const char *path, char *buf, uint32_t max_len, uint32_t *out_len);
bool io_fs_open(fs_file_t *file, const char *path);
bool io_fs_read(fs_file_t *file, void *buf, uint32_t len, uint32_t *out_read);
bool io_fs_seek(fs_file_t *file, uint64_t offset);
void io_fs_close(fs_file_t *file);
bool io_fs_read_file(const char *path, void *buf, uint32_t max_len, uint32_t *out_len);
bool io_fs_read_at(const char *path, uint64_t offset, void *buf, uint32_t len, uint32_t *out_read);
bool io_fs_dir_open(fs_dir_t *dir, const char *path);
bool io_fs_dir_next(fs_dir_t *dir, fs_dir_entry_t *out);
bool io_fs_list_dir(const char *path, fs_dir_cb_t cb, void *ctx);
bool io_fs_ls(const char *path);
bool io_fs_cat(const char *path, uint32_t max_bytes);
#endif
