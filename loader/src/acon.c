#include <acon.h>
#include <display.h>
#include <glyph.h>
#include <hw_regs.h>
#include <mmio.h>

constexpr uint32_t ACON_COLS = DISPLAY_WIDTH / FONT_W;
constexpr uint32_t ACON_ROWS = DISPLAY_HEIGHT / FONT_H;

static uint32_t g_col = 0u;
static uint32_t g_row = 0u;
static uint32_t g_fg = 0xffe5'e5e5u;
static uint32_t g_bg = 0xff00'0000u;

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

    for (uint32_t y = 0u; y < FONT_H; y++) {
        uint8_t bits = glyph[y];
        uintptr_t row_off = ((uintptr_t)(base_y + y) * DISPLAY_STRIDE) + ((uintptr_t)base_x * 4u);
        for (uint32_t x = 0u; x < FONT_W; x++) {
            uint32_t px = ((bits & (0x80u >> x)) != 0u) ? g_fg : g_bg;
            *(volatile uint32_t *)(VRAM_BASE + row_off + ((uintptr_t)x * 4u)) = px;
        }
    }
}

void acon_init(uint32_t fg, uint32_t bg)
{
    g_fg = fg;
    g_bg = bg;
    acon_clear();
}

void acon_clear(void)
{
    g_col = 0u;
    g_row = 0u;
    display_clear(g_bg);
}

void acon_putc(char ch)
{
    uint8_t c = (uint8_t)ch;

    switch (c) {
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
