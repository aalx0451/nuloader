#include <acon.h>
#include <display.h>
#include <glyph.h>
#include <hw_regs.h>
#include <mmio.h>
#include <string.h>

constexpr uint32_t ACON_COLS = DISPLAY_WIDTH / FONT_W;
constexpr uint32_t ACON_ROWS = DISPLAY_HEIGHT / FONT_H;
constexpr uint32_t CSI_MAX_PARAMS = 16u;

typedef enum : uint32_t {
    ACON_TEXT = 0u,
    ACON_ESC = 1u,
    ACON_CSI = 2u,
} acon_state_t;

static uint32_t g_col, g_row;
static uint32_t g_default_fg = 0xffe5'e5e5u, g_default_bg = 0xff00'0000u;
static uint32_t g_fg = 0xffe5'e5e5u, g_bg = 0xff00'0000u;
static int32_t g_fg_idx = -1;
static bool g_bold, g_underline, g_reverse;

static acon_state_t g_state = ACON_TEXT;
static uint32_t g_csi[CSI_MAX_PARAMS], g_csi_len;
static bool g_csi_in_num, g_csi_private;

[[gnu::always_inline]] static inline uint32_t min(uint32_t a, uint32_t b)
{
    return (a < b) ? a : b;
}

static uint32_t acon_color256(uint32_t idx)
{
    static constexpr uint32_t BASE16[16] = {
        0xff00'0000u,
        0xffcd'0000u,
        0xff00'cd00u,
        0xffcd'cd00u,
        0xff3b'78ffu,
        0xffcd'00cdu,
        0xff00'cdcdu,
        0xffe5'e5e5u,
        0xff7f'7f7fu,
        0xffff'0000u,
        0xff00'ff00u,
        0xffff'ff00u,
        0xff5c'5cffu,
        0xffff'00ffu,
        0xff00'ffffu,
        0xffff'ffffu,
    };

    if (idx < 16u)
        return BASE16[idx];
    if (idx < 232u) {
        uint32_t c = idx - 16u;
        uint32_t r = c / 36u, g = (c / 6u) % 6u, b = c % 6u;
        return 0xff00'0000u | ((r ? 55u + r * 40u : 0u) << 16) | ((g ? 55u + g * 40u : 0u) << 8) |
               (b ? 55u + b * 40u : 0u);
    }
    if (idx < 256u)
        return 0xff00'0000u | ((8u + (idx - 232u) * 10u) * 0x01'0101u);
    return g_default_fg;
}

static void acon_reset_attrs()
{
    g_fg = g_default_fg;
    g_bg = g_default_bg;
    g_fg_idx = -1;
    g_bold = g_underline = g_reverse = false;
}

static void acon_apply_sgr()
{
    if (g_csi_len == 0u) {
        acon_reset_attrs();
        return;
    }

    for (uint32_t i = 0u; i < g_csi_len; i++) {
        auto p = g_csi[i];
        switch (p) {
        case 0u:
            acon_reset_attrs();
            break;
        case 1u:
        case 22u:
            g_bold = (p == 1u);
            if (g_fg_idx >= 0 && g_fg_idx < 8)
                g_fg = acon_color256((uint32_t)g_fg_idx + (g_bold ? 8u : 0u));
            break;
        case 4u:
        case 24u:
            g_underline = (p == 4u);
            break;
        case 7u:
        case 27u:
            g_reverse = (p == 7u);
            break;
        case 30u ... 37u:
            g_fg_idx = (int32_t)(p - 30u);
            g_fg = acon_color256((uint32_t)g_fg_idx + (g_bold ? 8u : 0u));
            break;
        case 39u:
            g_fg_idx = -1;
            g_fg = g_default_fg;
            break;
        case 40u ... 47u:
            g_bg = acon_color256(p - 40u);
            break;
        case 49u:
            g_bg = g_default_bg;
            break;
        case 90u ... 97u:
            g_fg_idx = -1;
            g_fg = acon_color256(p - 90u + 8u);
            break;
        case 100u ... 107u:
            g_bg = acon_color256(p - 100u + 8u);
            break;
        case 38u:
        case 48u:
            if (i + 1u < g_csi_len) {
                auto mode = g_csi[i + 1u], rgb = 0u;
                bool ok = false;
                if (mode == 5u && i + 2u < g_csi_len) {
                    rgb = acon_color256(g_csi[i + 2u] & 0xffu);
                    i += 2u;
                    ok = true;
                } else if (mode == 2u && i + 4u < g_csi_len) {
                    rgb = 0xff00'0000u | ((g_csi[i + 2u] & 0xffu) << 16) |
                          ((g_csi[i + 3u] & 0xffu) << 8) | (g_csi[i + 4u] & 0xffu);
                    i += 4u;
                    ok = true;
                }
                if (ok) {
                    if (p == 38u) {
                        g_fg_idx = -1;
                        g_fg = rgb;
                    } else {
                        g_bg = rgb;
                    }
                }
            }
            break;
        default:
            break;
        }
    }
}

static void acon_erase_cells(uint32_t col_start, uint32_t row, uint32_t count)
{
    if (col_start >= ACON_COLS || row >= ACON_ROWS || count == 0u)
        return;
    display_fill_rect(
        col_start * FONT_W, row * FONT_H, min(count, ACON_COLS - col_start) * FONT_W, FONT_H, g_bg);
}

static void acon_erase_line(uint32_t mode)
{
    switch (mode) {
    case 0u:
        acon_erase_cells(g_col, g_row, (g_col < ACON_COLS) ? (ACON_COLS - g_col) : 0u);
        break;
    case 1u:
        acon_erase_cells(0u, g_row, g_col + 1u);
        break;
    case 2u:
        acon_erase_cells(0u, g_row, ACON_COLS);
        break;
    default:
        break;
    }
}

static void acon_erase_display(uint32_t mode)
{
    switch (mode) {
    case 0u:
        acon_erase_line(0u);
        if (g_row + 1u < ACON_ROWS)
            display_fill_rect(
                0u, (g_row + 1u) * FONT_H, DISPLAY_WIDTH, (ACON_ROWS - g_row - 1u) * FONT_H, g_bg);
        break;
    case 1u:
        if (g_row > 0u)
            display_fill_rect(0u, 0u, DISPLAY_WIDTH, g_row * FONT_H, g_bg);
        acon_erase_line(1u);
        break;
    case 2u:
    case 3u:
        display_clear(g_bg);
        break;
    default:
        break;
    }
}

static uint32_t csi_param_nz(uint32_t idx, uint32_t def_val)
{
    return (idx < g_csi_len && g_csi[idx] != 0u) ? g_csi[idx] : def_val;
}

static void acon_dispatch_csi(uint8_t cmd)
{
    if (g_csi_private)
        return;

    switch (cmd) {
    case 'm':
        acon_apply_sgr();
        break;
    case 'A': {
        uint32_t n = csi_param_nz(0u, 1u);
        g_row = (g_row > n) ? (g_row - n) : 0u;
        break;
    }
    case 'B':
        g_row = min(g_row + csi_param_nz(0u, 1u), ACON_ROWS - 1u);
        break;
    case 'C':
        g_col = min(g_col + csi_param_nz(0u, 1u), ACON_COLS - 1u);
        break;
    case 'D': {
        uint32_t n = csi_param_nz(0u, 1u), cur = min(g_col, ACON_COLS - 1u);
        g_col = (cur > n) ? (cur - n) : 0u;
        break;
    }
    case 'G':
        g_col = min(csi_param_nz(0u, 1u) - 1u, ACON_COLS - 1u);
        break;
    case 'H':
    case 'f':
        g_row = min(csi_param_nz(0u, 1u) - 1u, ACON_ROWS - 1u);
        g_col = min(csi_param_nz(1u, 1u) - 1u, ACON_COLS - 1u);
        break;
    case 'J':
        acon_erase_display((g_csi_len > 0u) ? g_csi[0] : 0u);
        break;
    case 'K':
        acon_erase_line((g_csi_len > 0u) ? g_csi[0] : 0u);
        break;
    default:
        break;
    }
}

static inline void acon_flush_vram()
{
    mmio_barrier();
    __asm__ volatile("dsb sy" ::: "memory");
}

static void acon_scroll_up()
{
    constexpr uintptr_t row_bytes = (uintptr_t)FONT_H * DISPLAY_STRIDE;
    constexpr uintptr_t total_bytes = (uintptr_t)DISPLAY_HEIGHT * DISPLAY_STRIDE;

    memmove((void *)VRAM_BASE, (const void *)(VRAM_BASE + row_bytes), total_bytes - row_bytes);
    display_fill_rect(0u, DISPLAY_HEIGHT - FONT_H, DISPLAY_WIDTH, FONT_H, g_bg);
}

static void acon_newline()
{
    g_col = 0u;
    if (++g_row >= ACON_ROWS) {
        acon_scroll_up();
        g_row = ACON_ROWS - 1u;
    }
}

static void acon_render_glyph(uint32_t col, uint32_t row, uint8_t ch)
{
    const uint8_t *glyph = font_glyph(ch);
    uint32_t fg = g_reverse ? g_bg : g_fg;
    uint32_t bg = g_reverse ? g_fg : g_bg;
    uintptr_t col_off = (uintptr_t)col * FONT_W * 4u;
    uintptr_t row_base = VRAM_BASE + (uintptr_t)(row * FONT_H) * DISPLAY_STRIDE + col_off;

    for (uint32_t y = 0u; y < FONT_H; y++) {
        uint8_t bits = (g_underline && y == 13u) ? 0xffu : glyph[y];
        uint32_t *dst = (uint32_t *)(row_base + (uintptr_t)y * DISPLAY_STRIDE);
        uint32_t px[8];
        px[0] = (bits & 0x80u) ? fg : bg;
        px[1] = (bits & 0x40u) ? fg : bg;
        px[2] = (bits & 0x20u) ? fg : bg;
        px[3] = (bits & 0x10u) ? fg : bg;
        px[4] = (bits & 0x08u) ? fg : bg;
        px[5] = (bits & 0x04u) ? fg : bg;
        px[6] = (bits & 0x02u) ? fg : bg;
        px[7] = (bits & 0x01u) ? fg : bg;
        memcpy(dst, px, sizeof(px));
    }
}

static void acon_init_state(uint32_t fg, uint32_t bg)
{
    g_default_fg = fg;
    g_default_bg = bg;
    g_state = ACON_TEXT;
    g_csi_len = 0u;
    g_csi_in_num = g_csi_private = false;
    g_col = g_row = 0u;
    acon_reset_attrs();
}

void acon_init(uint32_t fg, uint32_t bg)
{
    acon_init_state(fg, bg);
    display_clear(g_bg);
}

void acon_init_noclear(uint32_t fg, uint32_t bg) { acon_init_state(fg, bg); }

void acon_clear()
{
    g_col = g_row = 0u;
    display_clear(g_bg);
}

void acon_clear_line(uint32_t row0)
{
    if (row0 >= ACON_ROWS)
        return;
    display_fill_rect(0u, row0 * FONT_H, DISPLAY_WIDTH, FONT_H, g_bg);
}

void acon_set_colors(uint32_t fg, uint32_t bg)
{
    g_fg_idx = -1;
    g_bold = g_underline = g_reverse = false;
    g_fg = fg;
    g_bg = bg;
}

void acon_set_cursor(uint32_t row0, uint32_t col0)
{
    g_row = min(row0, ACON_ROWS - 1u);
    g_col = min(col0, ACON_COLS - 1u);
}

void acon_flush() { acon_flush_vram(); }

void acon_reset()
{
    g_state = ACON_TEXT;
    g_csi_len = 0u;
    g_csi_in_num = g_csi_private = false;
    acon_reset_attrs();
    acon_clear();
}

void acon_putc_raw(char ch)
{
    uint8_t c = (uint8_t)ch;

    if (g_state == ACON_ESC) {
        if (c == '[') {
            g_state = ACON_CSI;
            g_csi_len = 0u;
            g_csi_in_num = g_csi_private = false;
        } else if (c == 'c') {
            acon_reset();
        } else {
            g_state = ACON_TEXT;
        }
        return;
    }

    if (g_state == ACON_CSI) {
        if (c == '?' && !g_csi_in_num && g_csi_len == 0u) {
            g_csi_private = true;
        } else if (c >= '0' && c <= '9') {
            uint32_t d = (uint32_t)(c - '0');
            if (!g_csi_in_num) {
                if (g_csi_len < CSI_MAX_PARAMS) {
                    g_csi[g_csi_len++] = d;
                    g_csi_in_num = true;
                }
            } else if (g_csi_len > 0u && g_csi[g_csi_len - 1u] <= 100'000u) {
                g_csi[g_csi_len - 1u] = g_csi[g_csi_len - 1u] * 10u + d;
            }
        } else if (c == ';') {
            if (!g_csi_in_num && g_csi_len < CSI_MAX_PARAMS)
                g_csi[g_csi_len++] = 0u;
            g_csi_in_num = false;
        } else if (c >= 0x40u && c <= 0x7eu) {
            if (g_csi_len > 0u && !g_csi_in_num && g_csi_len < CSI_MAX_PARAMS)
                g_csi[g_csi_len++] = 0u;
            acon_dispatch_csi(c);
            g_state = ACON_TEXT;
        } else if (c < 0x20u || c > 0x7eu) {
            g_state = ACON_TEXT;
        }
        return;
    }

    switch (c) {
    case '\x1b':
        g_state = ACON_ESC;
        break;
    case '\n':
        acon_newline();
        break;
    case '\r':
        g_col = 0u;
        break;
    case '\t': {
        if (g_col >= ACON_COLS)
            acon_newline();
        uint32_t spaces = 4u - (g_col & 3u);
        for (uint32_t i = 0u; i < spaces && g_col < ACON_COLS; i++)
            acon_putc_raw(' ');
        break;
    }
    case '\b':
        if (g_col > 0u)
            acon_render_glyph(--g_col, g_row, ' ');
        break;
    default:
        if (c < 0x20u || c == 0x7fu)
            break;
        if (g_col >= ACON_COLS)
            acon_newline();
        acon_render_glyph(g_col++, g_row, c);
        break;
    }
}

void acon_putc(char ch)
{
    acon_putc_raw(ch);
    acon_flush_vram();
}

void acon_puts(const char *s)
{
    if (s == nullptr)
        return;
    while (*s != '\0')
        acon_putc_raw(*s++);
    acon_flush_vram();
}
