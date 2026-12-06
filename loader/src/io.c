#include <acon.h>
#include <display.h>
#include <gpio.h>
#include <hw_regs.h>
#include <i2c.h>
#include <io.h>
#include <pmu.h>
#include <timer.h>
#include <wdt.h>

constexpr uint32_t IO_BTN_POLL_US = 1'000u;

static uint64_t g_boot_ticks = 0ull;
static bool g_bl_on = false;
static uint16_t g_bl_level = 0u;

static int out_char(char ch)
{
    acon_putc(ch);
    return 1;
}

static int out_repeat(char ch, uint32_t count)
{
    int written = 0;
    for (uint32_t i = 0u; i < count; i++) {
        written += out_char(ch);
    }
    return written;
}

static int out_str(const char *s, uint32_t width, bool left_align)
{
    if (s == nullptr) {
        s = "(null)";
    }

    uint32_t len = 0u;
    while (s[len] != '\0') {
        len++;
    }

    int written = 0;
    uint32_t pad = (width > len) ? (width - len) : 0u;
    if (!left_align) {
        written += out_repeat(' ', pad);
    }
    for (uint32_t i = 0u; i < len; i++) {
        written += out_char(s[i]);
    }
    if (left_align) {
        written += out_repeat(' ', pad);
    }
    return written;
}

static int out_uint(uint64_t val,
                    uint32_t base,
                    bool upper,
                    bool neg,
                    const char *prefix,
                    uint32_t width,
                    bool zero_pad,
                    bool left_align)
{
    char buf[64];
    uint32_t digits = 0u;

    do {
        uint32_t d = (uint32_t)(val % base);
        val /= base;
        buf[digits++] = (char)((d < 10u) ? ('0' + d) : ((upper ? 'A' : 'a') + (d - 10u)));
    } while (val != 0ull);

    uint32_t prefix_len = neg ? 1u : 0u;
    if (prefix != nullptr) {
        while (prefix[prefix_len - (neg ? 1u : 0u)] != '\0') {
            prefix_len++;
        }
    }

    uint32_t total = prefix_len + digits;
    uint32_t pad = (width > total) ? (width - total) : 0u;

    int written = 0;
    if (!left_align && !zero_pad) {
        written += out_repeat(' ', pad);
    }
    if (neg) {
        written += out_char('-');
    }
    if (prefix != nullptr) {
        for (const char *p = prefix; *p != '\0'; p++) {
            written += out_char(*p);
        }
    }
    if (!left_align && zero_pad) {
        written += out_repeat('0', pad);
    }

    while (digits > 0u) {
        written += out_char(buf[--digits]);
    }

    if (left_align) {
        written += out_repeat(' ', pad);
    }
    return written;
}

void io_init(void)
{
    g_boot_ticks = timer_ticks();

    gpio_cfg_input(GPIO_PIN_HOLD);
    gpio_cfg_input(GPIO_PIN_VOLUP);
    gpio_cfg_input(GPIO_PIN_VOLDOWN);

    i2c0_init();
    io_set_backlight(false, 0u);

    display_init();
    acon_init(0xffe5'e5e5u, 0xff00'0000u);
}

void io_set_backlight(bool on, uint16_t level)
{
    if (level > PMU_BL_LEVEL_MAX) {
        level = PMU_BL_LEVEL_MAX;
    }
    g_bl_on = on;
    g_bl_level = on ? level : 0u;
    pmu_backlight_set(on, g_bl_level);
}

bool io_backlight_on(void) { return g_bl_on; }
uint16_t io_backlight_level(void) { return g_bl_level; }

[[noreturn]] void io_reboot(void)
{
    io_set_backlight(false, 0u);
    display_quiesce();
    wdt_reboot();
}

void io_clear(void) { acon_clear(); }
void io_console_reset(void) { acon_reset(); }

void io_set_color(uint32_t fg, uint32_t bg)
{
    printf("\x1b[38;2;%u;%u;%u;48;2;%u;%u;%um",
           (fg >> 16) & 0xffu,
           (fg >> 8) & 0xffu,
           fg & 0xffu,
           (bg >> 16) & 0xffu,
           (bg >> 8) & 0xffu,
           bg & 0xffu);
}

void putc(char ch) { acon_putc(ch); }

int puts(const char *s)
{
    int n = out_str(s, 0u, false);
    n += out_char('\n');
    return n;
}

__attribute__((format(printf, 1, 0))) int vprintf(const char *fmt, va_list ap)
{
    if (fmt == nullptr) {
        return 0;
    }

    int written = 0;
    while (*fmt != '\0') {
        if (*fmt != '%') {
            written += out_char(*fmt);
            fmt++;
            continue;
        }

        fmt++;
        if (*fmt == '\0') {
            break;
        }

        bool left_align = false;
        bool zero_pad = false;
        while (*fmt == '-' || *fmt == '0') {
            if (*fmt == '-') {
                left_align = true;
            } else {
                zero_pad = true;
            }
            fmt++;
        }
        if (left_align) {
            zero_pad = false;
        }

        uint32_t width = 0u;
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10u + (uint32_t)(*fmt - '0');
            fmt++;
        }

        uint32_t len_mod = 0u;
        while (*fmt == 'l') {
            len_mod++;
            fmt++;
        }

        char spec = *fmt;
        if (spec == '\0') {
            break;
        }
        fmt++;

        switch (spec) {
        case '%':
            written += out_char('%');
            break;
        case 'c': {
            char c = (char)va_arg(ap, int);
            if (!left_align && width > 1u) {
                written += out_repeat(' ', width - 1u);
            }
            written += out_char(c);
            if (left_align && width > 1u) {
                written += out_repeat(' ', width - 1u);
            }
            break;
        }
        case 's': {
            const char *s = va_arg(ap, const char *);
            written += out_str(s, width, left_align);
            break;
        }
        case 'd':
        case 'i': {
            int64_t sval = 0;
            if (len_mod >= 2u) {
                sval = va_arg(ap, long long);
            } else if (len_mod == 1u) {
                sval = (int64_t)va_arg(ap, long);
            } else {
                sval = (int64_t)va_arg(ap, int);
            }
            bool neg = sval < 0;
            uint64_t uval = neg ? (0ull - (uint64_t)sval) : (uint64_t)sval;
            written += out_uint(uval, 10u, false, neg, nullptr, width, zero_pad, left_align);
            break;
        }
        case 'u':
        case 'x':
        case 'X': {
            uint64_t uval = 0ull;
            if (len_mod >= 2u) {
                uval = va_arg(ap, unsigned long long);
            } else if (len_mod == 1u) {
                uval = (uint64_t)va_arg(ap, unsigned long);
            } else {
                uval = (uint64_t)va_arg(ap, unsigned int);
            }
            uint32_t base = (spec == 'u') ? 10u : 16u;
            bool upper = (spec == 'X');
            written += out_uint(uval, base, upper, false, nullptr, width, zero_pad, left_align);
            break;
        }
        case 'p': {
            uintptr_t ptr = (uintptr_t)va_arg(ap, const void *);
            written += out_uint((uint64_t)ptr,
                                16u,
                                false,
                                false,
                                "0x",
                                (width > 2u) ? width : 10u,
                                true,
                                left_align);
            break;
        }
        default:
            written += out_char('%');
            written += out_char(spec);
            break;
        }
    }

    return written;
}

__attribute__((format(printf, 1, 2))) int printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vprintf(fmt, ap);
    va_end(ap);
    return n;
}

void io_hexdump(const void *data, uint32_t len, uint64_t base_addr)
{
    if (data == nullptr || len == 0u) {
        return;
    }
    const uint8_t *p = (const uint8_t *)data;
    for (uint32_t off = 0u; off < len; off += 16u) {
        printf("%08llx: ", (unsigned long long)(base_addr + off));
        for (uint32_t i = 0u; i < 16u; i++) {
            if (off + i < len) {
                printf("%02x ", (uint32_t)p[off + i]);
            } else {
                out_repeat(' ', 3u);
            }
            if (i == 7u) {
                putc(' ');
            }
        }
        putc('|');
        for (uint32_t i = 0u; i < 16u && (off + i) < len; i++) {
            uint8_t c = p[off + i];
            putc((c >= 0x20u && c <= 0x7eu) ? (char)c : '.');
        }
        puts("|");
    }
}

uint64_t io_ticks(void) { return timer_ticks(); }

uint64_t io_uptime_us(void) { return (timer_ticks() - g_boot_ticks) / TIMER_TICKS_PER_US; }

uint64_t io_uptime_ms(void) { return io_uptime_us() / 1000ull; }

void io_delay_us(uint32_t us) { timer_delay_us(us); }

void io_delay_ms(uint32_t ms)
{
    while (ms > 0u) {
        uint32_t chunk = (ms > 1000u) ? 1000u : ms;
        timer_delay_us(chunk * 1000u);
        ms -= chunk;
    }
}

bool btn_pressed(btn_id_t btn)
{
    switch ((uint32_t)btn) {
    case BTN_POWER:
        return gpio_read_active_low(GPIO_PIN_HOLD);
    case BTN_VOL_UP:
        return gpio_read_active_low(GPIO_PIN_VOLUP);
    case BTN_VOL_DOWN:
        return gpio_read_active_low(GPIO_PIN_VOLDOWN);
    default:
        return false;
    }
}

uint32_t btn_mask(void)
{
    uint32_t mask = 0u;
    if (btn_pressed(BTN_POWER)) {
        mask |= BTN_MASK_POWER;
    }
    if (btn_pressed(BTN_VOL_UP)) {
        mask |= BTN_MASK_VOL_UP;
    }
    if (btn_pressed(BTN_VOL_DOWN)) {
        mask |= BTN_MASK_VOL_DOWN;
    }
    return mask;
}

void btn_wait_release(btn_id_t btn)
{
    while (btn_pressed(btn)) {
        timer_delay_us(IO_BTN_POLL_US);
    }
}

btn_id_t btn_wait_press(void)
{
    for (;;) {
        if (btn_pressed(BTN_POWER)) {
            return BTN_POWER;
        }
        if (btn_pressed(BTN_VOL_UP)) {
            return BTN_VOL_UP;
        }
        if (btn_pressed(BTN_VOL_DOWN)) {
            return BTN_VOL_DOWN;
        }
        timer_delay_us(IO_BTN_POLL_US);
    }
}

btn_id_t io_btn_wait_click(void)
{
    btn_id_t b = btn_wait_press();
    btn_wait_release(b);
    return b;
}

bool io_btn_wait_press_timeout(uint32_t timeout_ms, btn_id_t *out_btn)
{
    uint64_t start = timer_ticks();
    uint64_t delta = (uint64_t)timeout_ms * 1000ull * TIMER_TICKS_PER_US;
    while ((timer_ticks() - start) < delta) {
        if (btn_pressed(BTN_POWER)) {
            if (out_btn != nullptr) {
                *out_btn = BTN_POWER;
            }
            return true;
        }
        if (btn_pressed(BTN_VOL_UP)) {
            if (out_btn != nullptr) {
                *out_btn = BTN_VOL_UP;
            }
            return true;
        }
        if (btn_pressed(BTN_VOL_DOWN)) {
            if (out_btn != nullptr) {
                *out_btn = BTN_VOL_DOWN;
            }
            return true;
        }
        timer_delay_us(IO_BTN_POLL_US);
    }
    return false;
}

bool io_fs_init(void) { return fs_init(); }
bool io_fs_ready(void) { return fs_is_ready(); }
bool io_fs_info(fs_info_t *out) { return fs_get_info(out); }
bool io_fs_stat(const char *path, fs_stat_t *out) { return fs_stat(path, out); }
bool io_fs_lstat(const char *path, fs_stat_t *out) { return fs_lstat(path, out); }
bool io_fs_exists(const char *path) { return fs_exists(path); }
bool io_fs_is_file(const char *path) { return fs_is_file(path); }
bool io_fs_is_dir(const char *path) { return fs_is_dir(path); }
bool io_fs_file_size(const char *path, uint64_t *out_size) { return fs_file_size(path, out_size); }
bool io_fs_readlink(const char *path, char *buf, uint32_t max_len, uint32_t *out_len)
{
    return fs_readlink(path, buf, max_len, out_len);
}
bool io_fs_open(fs_file_t *file, const char *path) { return fs_open(file, path); }
bool io_fs_read(fs_file_t *file, void *buf, uint32_t len, uint32_t *out_read)
{
    return fs_read(file, buf, len, out_read);
}
bool io_fs_seek(fs_file_t *file, uint64_t offset) { return fs_seek(file, offset); }
void io_fs_close(fs_file_t *file) { fs_close(file); }
bool io_fs_read_file(const char *path, void *buf, uint32_t max_len, uint32_t *out_len)
{
    return fs_read_file(path, buf, max_len, out_len);
}
bool io_fs_read_at(const char *path, uint64_t offset, void *buf, uint32_t len, uint32_t *out_read)
{
    return fs_read_at(path, offset, buf, len, out_read);
}
bool io_fs_dir_open(fs_dir_t *dir, const char *path) { return fs_dir_open(dir, path); }
bool io_fs_dir_next(fs_dir_t *dir, fs_dir_entry_t *out) { return fs_dir_next(dir, out); }
bool io_fs_list_dir(const char *path, fs_dir_cb_t cb, void *ctx)
{
    return fs_list_dir(path, cb, ctx);
}

bool io_fs_ls(const char *path)
{
    fs_dir_t dir;
    if (!fs_dir_open(&dir, path)) {
        return false;
    }
    fs_dir_entry_t e;
    uint32_t count = 0u;
    while (fs_dir_next(&dir, &e)) {
        count++;
        if (e.type == FS_TYPE_DIR) {
            printf("  \x1b[1;34m%-28s\x1b[0m  <DIR>\n", e.name);
        } else if (e.type == FS_TYPE_SYMLINK) {
            printf("  \x1b[1;36m%-28s\x1b[0m  <LNK>  %llu B\n", e.name, (unsigned long long)e.size);
        } else {
            printf("  %-28s         %llu B\n", e.name, (unsigned long long)e.size);
        }
    }
    printf("  (%u entries)\n", count);
    return true;
}

bool io_fs_cat(const char *path, uint32_t max_bytes)
{
    fs_file_t f;
    if (!fs_open(&f, path)) {
        return false;
    }

    char buf[512];
    uint64_t rem64 =
        (max_bytes == 0u || (uint64_t)max_bytes > f.size) ? f.size : (uint64_t)max_bytes;
    while (rem64 > 0ull) {
        uint32_t chunk = (rem64 > (uint64_t)sizeof(buf)) ? (uint32_t)sizeof(buf) : (uint32_t)rem64;
        uint32_t got = 0u;
        if (!fs_read(&f, buf, chunk, &got) || got == 0u) {
            break;
        }
        for (uint32_t i = 0u; i < got; i++) {
            putc(buf[i]);
        }
        rem64 -= got;
    }
    fs_close(&f);
    return true;
}
