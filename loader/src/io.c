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
    gpio_cfg_input(GPIO_PIN_HOLD);
    gpio_cfg_input(GPIO_PIN_VOLUP);
    gpio_cfg_input(GPIO_PIN_VOLDOWN);

    i2c0_init();
    pmu_backlight_set(false, 0u);

    display_init();
    acon_init(0xffe5'e5e5u, 0xff00'0000u);
}

void io_set_backlight(bool on, uint16_t level) { pmu_backlight_set(on, level); }

[[noreturn]] void io_reboot(void)
{
    pmu_backlight_set(false, 0u);
    display_quiesce();
    wdt_reboot();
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
