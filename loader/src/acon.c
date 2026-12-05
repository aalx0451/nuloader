#include <acon.h>
#include <display.h>
#include <glyph.h>
#include <hw_regs.h>
#include <mmio.h>

constexpr uint32_t ACON_COLS = DISPLAY_WIDTH / FONT_W;
constexpr uint32_t ACON_ROWS = DISPLAY_HEIGHT / FONT_H;
constexpr uint32_t CSI_MAX_PARAMS = 16u;

typedef enum : uint32_t {
    ACON_TEXT = 0u,
    ACON_ESC = 1u,
    ACON_CSI = 2u,
} acon_state_t;

static uint32_t g_col = 0u;
static uint32_t g_row = 0u;

static uint32_t g_default_fg = 0xffe5'e5e5u;
static uint32_t g_default_bg = 0xff00'0000u;
static uint32_t g_fg = 0xffe5'e5e5u;
static uint32_t g_bg = 0xff00'0000u;
static int32_t g_fg_idx = -1;

static bool g_bold = false;
static bool g_underline = false;
static bool g_reverse = false;

static acon_state_t g_state = ACON_TEXT;
static uint32_t g_csi[CSI_MAX_PARAMS];
static uint32_t g_csi_len = 0u;
static bool g_csi_in_num = false;
static bool g_csi_private = false;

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

    if (idx < 16u) {
        return BASE16[idx];
    }
    if (idx < 232u) {
        uint32_t c = idx - 16u;
        uint32_t r = c / 36u;
        uint32_t g = (c / 6u) % 6u;
        uint32_t b = c % 6u;
        uint32_t rv = (r == 0u) ? 0u : (55u + r * 40u);
        uint32_t gv = (g == 0u) ? 0u : (55u + g * 40u);
        uint32_t bv = (b == 0u) ? 0u : (55u + b * 40u);
        return 0xff00'0000u | (rv << 16) | (gv << 8) | bv;
    }
    if (idx < 256u) {
        uint32_t v = 8u + (idx - 232u) * 10u;
        return 0xff00'0000u | (v << 16) | (v << 8) | v;
    }
    return g_default_fg;
}

static void acon_reset_attrs(void)
{
    g_fg = g_default_fg;
    g_bg = g_default_bg;
    g_fg_idx = -1;
    g_bold = false;
    g_underline = false;
    g_reverse = false;
}

static void acon_apply_sgr(void)
{
    if (g_csi_len == 0u) {
        acon_reset_attrs();
        return;
    }

    for (uint32_t i = 0u; i < g_csi_len; i++) {
        uint32_t p = g_csi[i];
        if (p == 0u) {
            acon_reset_attrs();
        } else if (p == 1u) {
            g_bold = true;
            if (g_fg_idx >= 0 && g_fg_idx < 8) {
                g_fg = acon_color256((uint32_t)g_fg_idx + 8u);
            }
        } else if (p == 4u) {
            g_underline = true;
        } else if (p == 7u) {
            g_reverse = true;
        } else if (p == 22u) {
            g_bold = false;
            if (g_fg_idx >= 0 && g_fg_idx < 8) {
                g_fg = acon_color256((uint32_t)g_fg_idx);
            }
        } else if (p == 24u) {
            g_underline = false;
        } else if (p == 27u) {
            g_reverse = false;
        } else if (p >= 30u && p <= 37u) {
            g_fg_idx = (int32_t)(p - 30u);
            g_fg = acon_color256((uint32_t)g_fg_idx + (g_bold ? 8u : 0u));
        } else if (p == 39u) {
            g_fg_idx = -1;
            g_fg = g_default_fg;
        } else if (p >= 40u && p <= 47u) {
            g_bg = acon_color256(p - 40u);
        } else if (p == 49u) {
            g_bg = g_default_bg;
        } else if (p >= 90u && p <= 97u) {
            g_fg_idx = -1;
            g_fg = acon_color256(p - 90u + 8u);
        } else if (p >= 100u && p <= 107u) {
            g_bg = acon_color256(p - 100u + 8u);
        } else if ((p == 38u || p == 48u) && (i + 1u < g_csi_len)) {
            uint32_t mode = g_csi[i + 1u];
            uint32_t rgb = 0u;
            bool ok = false;

            if (mode == 5u && (i + 2u < g_csi_len)) {
                rgb = acon_color256(g_csi[i + 2u] & 0xffu);
                i += 2u;
                ok = true;
            } else if (mode == 2u && (i + 4u < g_csi_len)) {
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
    }
}

static void acon_erase_cells(uint32_t col_start, uint32_t row, uint32_t count)
{
    if (col_start >= ACON_COLS || row >= ACON_ROWS || count == 0u) {
        return;
    }
    uint32_t avail = ACON_COLS - col_start;
    if (count > avail) {
        count = avail;
    }
    display_fill_rect(col_start * FONT_W, row * FONT_H, count * FONT_W, FONT_H, g_bg);
}

static void acon_erase_line(uint32_t mode)
{
    switch (mode) {
    case 0u:
        if (g_col < ACON_COLS) {
            acon_erase_cells(g_col, g_row, ACON_COLS - g_col);
        }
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
        if (g_row + 1u < ACON_ROWS) {
            display_fill_rect(
                0u, (g_row + 1u) * FONT_H, DISPLAY_WIDTH, (ACON_ROWS - g_row - 1u) * FONT_H, g_bg);
        }
        break;
    case 1u:
        if (g_row > 0u) {
            display_fill_rect(0u, 0u, DISPLAY_WIDTH, g_row * FONT_H, g_bg);
        }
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
    if (idx >= g_csi_len) {
        return def_val;
    }
    return (g_csi[idx] == 0u) ? def_val : g_csi[idx];
}

static void acon_dispatch_csi(uint8_t cmd)
{
    if (g_csi_private) {
        return;
    }

    switch (cmd) {
    case 'm':
        acon_apply_sgr();
        break;
    case 'A': {
        uint32_t n = csi_param_nz(0u, 1u);
        g_row = (g_row > n) ? (g_row - n) : 0u;
        break;
    }
    case 'B': {
        uint32_t n = csi_param_nz(0u, 1u);
        g_row += n;
        if (g_row >= ACON_ROWS) {
            g_row = ACON_ROWS - 1u;
        }
        break;
    }
    case 'C': {
        uint32_t n = csi_param_nz(0u, 1u);
        g_col += n;
        if (g_col >= ACON_COLS) {
            g_col = ACON_COLS - 1u;
        }
        break;
    }
    case 'D': {
        uint32_t n = csi_param_nz(0u, 1u);
        uint32_t cur = (g_col >= ACON_COLS) ? (ACON_COLS - 1u) : g_col;
        g_col = (cur > n) ? (cur - n) : 0u;
        break;
    }
    case 'G': {
        uint32_t col = csi_param_nz(0u, 1u) - 1u;
        g_col = (col < ACON_COLS) ? col : (ACON_COLS - 1u);
        break;
    }
    case 'H':
    case 'f': {
        uint32_t row = csi_param_nz(0u, 1u) - 1u;
        uint32_t col = csi_param_nz(1u, 1u) - 1u;
        g_row = (row < ACON_ROWS) ? row : (ACON_ROWS - 1u);
        g_col = (col < ACON_COLS) ? col : (ACON_COLS - 1u);
        break;
    }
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

static void acon_flush_vram(void)
{
    mmio_barrier();
    __asm__ volatile("dsb sy" ::: "memory");
}

static void acon_scroll_up(void)
{
    constexpr uintptr_t row_bytes = (uintptr_t)FONT_H * DISPLAY_STRIDE;
    constexpr uintptr_t total_bytes = (uintptr_t)DISPLAY_HEIGHT * DISPLAY_STRIDE;

    for (uintptr_t off = row_bytes; off < total_bytes; off += 16u) {
        uint32_t p0 = *(volatile uint32_t *)(VRAM_BASE + off + 0u);
        uint32_t p1 = *(volatile uint32_t *)(VRAM_BASE + off + 4u);
        uint32_t p2 = *(volatile uint32_t *)(VRAM_BASE + off + 8u);
        uint32_t p3 = *(volatile uint32_t *)(VRAM_BASE + off + 12u);
        uintptr_t dst = VRAM_BASE + off - row_bytes;
        *(volatile uint32_t *)(dst + 0u) = p0;
        *(volatile uint32_t *)(dst + 4u) = p1;
        *(volatile uint32_t *)(dst + 8u) = p2;
        *(volatile uint32_t *)(dst + 12u) = p3;
    }
    display_fill_rect(0u, DISPLAY_HEIGHT - FONT_H, DISPLAY_WIDTH, FONT_H, g_bg);
}

static void acon_newline(void)
{
    g_col = 0u;
    g_row++;
    if (g_row >= ACON_ROWS) {
        acon_scroll_up();
        g_row = ACON_ROWS - 1u;
    }
}

static void acon_render_glyph(uint32_t col, uint32_t row, uint8_t ch)
{
    const uint8_t *glyph = font_glyph(ch);
    uint32_t base_x = col * FONT_W;
    uint32_t base_y = row * FONT_H;
    uint32_t fg = g_reverse ? g_bg : g_fg;
    uint32_t bg = g_reverse ? g_fg : g_bg;

    for (uint32_t y = 0u; y < FONT_H; y++) {
        uint8_t bits = (g_underline && y == 13u) ? 0xffu : glyph[y];
        uintptr_t row_off = ((uintptr_t)(base_y + y) * DISPLAY_STRIDE) + ((uintptr_t)base_x * 4u);
        for (uint32_t x = 0u; x < FONT_W; x++) {
            uint32_t px = ((bits & (0x80u >> x)) != 0u) ? fg : bg;
            *(volatile uint32_t *)(VRAM_BASE + row_off + ((uintptr_t)x * 4u)) = px;
        }
    }
}

void acon_init(uint32_t fg, uint32_t bg)
{
    g_default_fg = fg;
    g_default_bg = bg;
    acon_reset();
}

void acon_clear(void)
{
    g_col = 0u;
    g_row = 0u;
    display_clear(g_bg);
}

void acon_reset(void)
{
    g_state = ACON_TEXT;
    g_csi_len = 0u;
    g_csi_in_num = false;
    g_csi_private = false;
    acon_reset_attrs();
    acon_clear();
}

void acon_putc(char ch)
{
    uint8_t c = (uint8_t)ch;

    switch ((uint32_t)g_state) {
    case ACON_ESC:
        if (c == '[') {
            g_state = ACON_CSI;
            g_csi_len = 0u;
            g_csi_in_num = false;
            g_csi_private = false;
        } else if (c == 'c') {
            acon_reset();
        } else {
            g_state = ACON_TEXT;
        }
        return;

    case ACON_CSI:
        if (c == '?' && !g_csi_in_num && g_csi_len == 0u) {
            g_csi_private = true;
            return;
        }
        if (c >= '0' && c <= '9') {
            if (!g_csi_in_num) {
                if (g_csi_len < CSI_MAX_PARAMS) {
                    g_csi[g_csi_len++] = (uint32_t)(c - '0');
                }
                g_csi_in_num = true;
            } else if (g_csi_len > 0u) {
                uint32_t idx = g_csi_len - 1u;
                if (g_csi[idx] <= 100'000u) {
                    g_csi[idx] = g_csi[idx] * 10u + (uint32_t)(c - '0');
                }
            }
            return;
        }
        if (c == ';') {
            if (!g_csi_in_num && g_csi_len < CSI_MAX_PARAMS) {
                g_csi[g_csi_len++] = 0u;
            }
            g_csi_in_num = false;
            return;
        }
        if (c >= 0x40u && c <= 0x7eu) {
            acon_dispatch_csi(c);
            g_state = ACON_TEXT;
            return;
        }
        if (c < 0x20u || c > 0x7eu) {
            g_state = ACON_TEXT;
        }
        return;

    default:
        break;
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
        uint32_t next = (g_col + 4u) & ~3u;
        while (g_col < next) {
            acon_putc(' ');
        }
        break;
    }
    case '\b':
        if (g_col > 0u) {
            g_col--;
            acon_render_glyph(g_col, g_row, ' ');
            acon_flush_vram();
        }
        break;
    default:
        if (c < 0x20u || c == 0x7fu) {
            break;
        }
        if (g_col >= ACON_COLS) {
            acon_newline();
        }
        acon_render_glyph(g_col, g_row, c);
        acon_flush_vram();
        g_col++;
        break;
    }
}

void acon_puts(const char *s)
{
    if (s == nullptr) {
        return;
    }
    while (*s != '\0') {
        acon_putc(*s);
        s++;
    }
}
