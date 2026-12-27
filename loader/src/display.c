#include <display.h>
#include <glyph.h>
#include <gpio.h>
#include <hw_regs.h>
#include <mipi.h>
#include <mmio.h>
#include <pmgr.h>
#include <timer.h>

#include <string.h>

constexpr uint32_t RGBOUT_TIMEOUT_US = 100'000u;

static display_panel_info_t g_panel_info;

static inline void dp_wr(uint32_t reg, uint32_t val) { mmio_write32(DP_BASE + reg, val); }
static inline void rgb_wr(uint32_t reg, uint32_t val) { mmio_write32(RGBOUT_BASE + reg, val); }

static inline void vram_flush()
{
    mmio_barrier();
    __asm__ volatile("dsb sy" ::: "memory");
}

static bool rgb_wait(uint32_t reg, uint32_t mask, uint32_t want)
{
    for (auto t = timer_timeout_start_us(RGBOUT_TIMEOUT_US); !timer_timeout_expired(t);)
        if ((mmio_read32(RGBOUT_BASE + reg) & mask) == want)
            return true;
    return false;
}

static void display_configure_pixel_clocks()
{
    (void)pmgr_clk_ensure_enabled(PMGR_CLK_VID0);
    (void)pmgr_clk_ensure_enabled(PMGR_CLK_VID1);
    (void)pmgr_clk_ensure_enabled(PMGR_CLK_DISP_DIV2);

    uint32_t pll3_hz = pmgr_get_pll3_freq();
    if (pll3_hz < DISPLAY_PIXCLK_HZ)
        return;

    uint32_t total_div = pll3_hz / DISPLAY_PIXCLK_HZ;
    if (total_div == 0u)
        total_div = 1u;

    uint32_t best_d1 = 1u, best_d2 = 1u;
    uint32_t best_err = 0xffff'ffffu;
    for (uint32_t d1 = 1u; d1 <= 31u; d1++) {
        uint32_t d2 = (total_div + d1 / 2u) / d1;
        if (d2 < 1u)
            d2 = 1u;
        if (d2 > 31u)
            d2 = 31u;
        uint32_t prod = d1 * d2;
        uint32_t err = (prod > total_div) ? (prod - total_div) : (total_div - prod);
        if (err < best_err || (err == best_err && d1 > best_d1)) {
            best_err = err;
            best_d1 = d1;
            best_d2 = d2;
            if (err == 0u)
                break;
        }
    }

    (void)pmgr_clk_set_div(PMGR_CLK_VID1, best_d1);
    (void)pmgr_clk_set_div(PMGR_CLK_DISP_DIV2, best_d2);
}

static void rgbout_enable(bool enable)
{
    uint32_t val = mmio_read32(RGBOUT_BASE + RGBOUT_REG_EN);
    if (enable) {
        rgb_wr(RGBOUT_REG_EN, val | 1u);
    } else {
        rgb_wr(RGBOUT_REG_EN, val & ~1u);
        (void)rgb_wait(RGBOUT_REG_EN, 2u, 2u);
    }
}

static void rgbout_load_gamma_lut()
{
    for (uint32_t bank = 0x14000u; bank <= 0x16000u; bank += 0x1000u) {
        rgb_wr(RGBOUT_REG_GAMMA_ADDR, 0u);
        rgb_wr(RGBOUT_REG_GAMMA_ADDR, bank);
        for (uint32_t i = 0u; i < 256u; i++) {
            uint32_t c0 = i * 4u, c1 = (i == 255u) ? 0x3ffu : ((i + 1u) * 4u);
            rgb_wr(RGBOUT_REG_GAMMA_DATA, 0x8000'0000u | (c0 << 10) | c1);
        }
    }
    rgb_wr(RGBOUT_REG_GAMMA_ADDR, 0u);
    rgb_wr(RGBOUT_REG_GAMMA_EN, 1u);
}

static void displaypipe_init_hw()
{
    dp_wr(DP_REG_INTR_CLR, 0xffff'ffffu);

    uint32_t ctl = mmio_read32(DP_BASE + DP_REG_CTL);
    dp_wr(DP_REG_CTL,
          (ctl & ~((7u << 8) | (0x7ffu << 16))) | 0x10u | (1u << 8) | (DISPLAY_WIDTH << 16));
    dp_wr(DP_REG_SIZE, (DISPLAY_WIDTH << 16) | DISPLAY_HEIGHT);
    dp_wr(DP_REG_TUNABLE_205C, 0x0180'01f0u);
    dp_wr(DP_REG_TUNABLE_2060, 0x0000'0100u);
    dp_wr(DP_REG_TUNABLE_105C, 0x0040'0001u);
    dp_wr(DP_REG_TUNABLE_2068, 0x0000'1000u);
    dp_wr(DP_REG_TUNABLE_2078, 0x0000'1000u);
    dp_wr(DP_REG_TUNABLE_2088, 0x0000'1000u);
    dp_wr(DP_REG_UNDERRUN_COLOR, 0x8000'0000u);

    rgb_wr(RGBOUT_REG_CTL, 0x100u);
    rgb_wait(RGBOUT_REG_CTL, 0x100u, 0u);
    timer_delay_us(1'000u);

    rgb_wr(RGBOUT_REG_CTL, 4u);
    rgb_wr(RGBOUT_REG_CFG, 3u);
    rgb_wr(RGBOUT_REG_UNK_14, 0x8000'0001u);
    rgb_wr(RGBOUT_REG_UNK_18, 0x0002'0408u);

    mmio_write32(DPLINK_BASE + DPLINK_REG_CFG, 0x0000'0042u);
    mmio_write32(DPLINK_BASE + DPLINK_REG_UNK_10, 0u);
    mmio_write32(DPLINK_BASE + DPLINK_REG_CTL, mmio_read32(DPLINK_BASE + DPLINK_REG_CTL) | 1u);

    rgb_wr(RGBOUT_REG_EN, 0u);
    rgb_wr(RGBOUT_REG_POL, 0u);

    uint32_t vtiming =
        ((DISPLAY_VFP - 1u) << 20) | ((DISPLAY_VBP - 1u) << 10) | (DISPLAY_VSYNC - 1u);
    rgb_wr(RGBOUT_REG_VTIMING, vtiming | 0x4000'0000u);
    rgb_wr(RGBOUT_REG_VTIMING, vtiming);
    rgb_wr(RGBOUT_REG_HTIMING,
           ((DISPLAY_HFP - 1u) << 16) | ((DISPLAY_HBP - 1u) << 8) | (DISPLAY_HSYNC - 1u));
    rgb_wr(RGBOUT_REG_ACTIVESIZE, ((DISPLAY_WIDTH - 1u) << 16) | (DISPLAY_HEIGHT - 1u));
}

static void displaypipe_set_ui_layer()
{
    uint32_t wh = (DISPLAY_WIDTH << 16) | DISPLAY_HEIGHT;

    dp_wr(DP_REG_UI0_MMU_EN, 0u);
    dp_wr(DP_REG_UI0_FMT, 1u);
    dp_wr(DP_REG_UI0_ADDR, (uint32_t)VRAM_BASE);
    dp_wr(DP_REG_UI0_STRIDE, (DISPLAY_STRIDE & ~0x3fu) | 2u);
    dp_wr(DP_REG_UI0_SRC_XY, 0u);
    dp_wr(DP_REG_UI0_SRC_SIZE, wh);
    dp_wr(DP_REG_UI0_DST_XY, 0u);
    dp_wr(DP_REG_UI0_DST_SIZE, wh);
    dp_wr(DP_REG_UI0_UNK_405C, 1u);
    dp_wr(DP_REG_UI0_UNK_4094, 0u);
    dp_wr(DP_REG_UI0_SCALE_X_OFF, 0u);
    dp_wr(DP_REG_UI0_SCALE_Y_OFF, 0u);
    dp_wr(DP_REG_UI0_SCALE_X, 0x0010'0000u);
    dp_wr(DP_REG_UI0_SCALE_Y, 0x0010'0000u);
    dp_wr(DP_REG_UI0_UNK_4060, 0u);
    dp_wr(DP_REG_UI0_CLIP_SIZE, wh);
    dp_wr(DP_REG_BLEND_CTL, 0xffff'0202u);
    dp_wr(DP_REG_ENAB, mmio_read32(DP_BASE + DP_REG_ENAB) | 0x100u);
}

static void pinot_read_panel_id()
{
    uint8_t raw[15] = {};
    uint32_t len = (uint32_t)sizeof(raw);
    if (!mipi_dsim_read_long(0x14u, 0xa1u, 0x00u, raw, &len) || len < 4u)
        return;

    uint32_t pid = ((uint32_t)raw[0] << 24) | ((uint32_t)raw[1] << 16) |
                   ((uint32_t)(raw[3] & 0xf0u) << 8) | ((uint32_t)(raw[2] & 0xf0u) << 4) |
                   ((uint32_t)(raw[3] & 0x07u) << 3) | ((uint32_t)(raw[2] & 0x07u)) |
                   ((uint32_t)(raw[2] & 0x08u) << 4) | ((uint32_t)(raw[3] & 0x08u) << 3);

    g_panel_info = (display_panel_info_t){
        .panel_id = pid,
        .default_color = (raw[3] & 0x08u) ? 0x0000'0000u : 0x00ff'ffffu,
        .backlight_cal = (len >= 6u) ? (uint32_t)raw[5] : 0u,
        .dot_pitch = 0x84u,
        .valid = (pid != 0u),
    };
    memcpy(g_panel_info.raw_panel_id, raw, sizeof(raw));
}

static void vram_fill32(uint32_t *dst, uint32_t count, uint32_t val)
{
    uintptr_t p = (uintptr_t)dst;
    uint32_t rem = count;
    while (rem > 0u && (p & 31u) != 0u) {
        *(uint32_t *)p = val;
        p += 4u;
        rem--;
    }
    if (rem >= 8u) {
        uint32_t blocks = rem >> 3;
        rem &= 7u;
        __asm__ volatile("mov r2, %2\n"
                         "mov r3, %2\n"
                         "mov r4, %2\n"
                         "mov r5, %2\n"
                         "mov r6, %2\n"
                         "mov r7, %2\n"
                         "mov r8, %2\n"
                         "mov r9, %2\n"
                         "1:\n"
                         "stmia %0!, {r2, r3, r4, r5, r6, r7, r8, r9}\n"
                         "subs %1, %1, #1\n"
                         "bne 1b\n"
                         : "+r"(p), "+r"(blocks)
                         : "r"(val)
                         : "r2", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "cc", "memory");
    }
    while (rem-- > 0u) {
        *(uint32_t *)p = val;
        p += 4u;
    }
}

static void pinot_init(void (*idle_work)())
{
    gpio_write(GPIO_PIN_LCD_RESET, false);
    gpio_write(GPIO_PIN_LCD_LDO, true);

    uint64_t t_ldo = timer_ticks();
    timer_delay_us(100u);
    mipi_dsim_init();
    while ((timer_ticks() - t_ldo) < (10'000ull * TIMER_TICKS_PER_US))
        __asm__ volatile("nop");

    gpio_write(GPIO_PIN_LCD_RESET, true);
    timer_delay_us(7'000u);

    mipi_dsim_send_short(0x05u, 0x11u, 0x00u);
    timer_delay_us(12u);
    mipi_dsim_set_hs(true);
    timer_delay_us(25'000u);

    pinot_read_panel_id();

    rgbout_enable(true);
    uint64_t t_rgb = timer_ticks();
    if (idle_work != nullptr)
        idle_work();
    while ((timer_ticks() - t_rgb) < (100'000ull * TIMER_TICKS_PER_US))
        __asm__ volatile("nop");

    mipi_dsim_send_short(0x05u, 0x29u, 0x00u);
    mipi_dsim_set_video(true);
    timer_delay_us(10'000u);
}

static void display_hw_off()
{
    dp_wr(DP_REG_ENAB, 0u);
    dp_wr(DP_REG_UI0_MMU_EN, 0u);
    gpio_write(GPIO_PIN_LCD_RESET, false);
    gpio_write(GPIO_PIN_LCD_LDO, false);
}

void display_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t argb)
{
    if (x >= DISPLAY_WIDTH || y >= DISPLAY_HEIGHT)
        return;
    uint32_t x_end = (w > DISPLAY_WIDTH - x) ? DISPLAY_WIDTH : (x + w);
    uint32_t y_end = (h > DISPLAY_HEIGHT - y) ? DISPLAY_HEIGHT : (y + h);
    uint32_t rect_w = x_end - x;
    uint32_t rect_h = y_end - y;
    if (rect_w == 0u || rect_h == 0u)
        return;

    if (x == 0u && rect_w == DISPLAY_WIDTH) {
        vram_fill32(
            (uint32_t *)(VRAM_BASE + (uintptr_t)y * DISPLAY_STRIDE), rect_h * DISPLAY_WIDTH, argb);
    } else {
        for (uint32_t py = y; py < y_end; py++) {
            uint32_t *dst = (uint32_t *)(VRAM_BASE + (uintptr_t)py * DISPLAY_STRIDE) + x;
            vram_fill32(dst, rect_w, argb);
        }
    }
    vram_flush();
}

void display_clear(uint32_t argb)
{
    display_fill_rect(0u, 0u, DISPLAY_WIDTH, DISPLAY_HEIGHT, argb);
}

void display_draw_splash(const char *text, uint32_t fg, uint32_t bg)
{
    display_clear(bg);
    if (text == nullptr || text[0] == '\0')
        return;

    constexpr uint32_t GLYPH_W = 20u, GLYPH_H = 40u; // 2.5x scaling: 8x16 -> 20x40
    uint32_t max_chars = (DISPLAY_WIDTH - 32u) / GLYPH_W;
    uint32_t len = (uint32_t)strlen(text);
    if (len > max_chars)
        len = max_chars;
    if (len == 0u)
        return;

    uint32_t start_x = (DISPLAY_WIDTH - len * GLYPH_W) / 2u;
    uint32_t start_y = (DISPLAY_HEIGHT - GLYPH_H) / 2u;

    static constexpr uint8_t X_MASK[GLYPH_W] = {
        0x80u, 0x80u, 0x80u, 0x40u, 0x40u, 0x20u, 0x20u, 0x20u, 0x10u, 0x10u,
        0x08u, 0x08u, 0x08u, 0x04u, 0x04u, 0x02u, 0x02u, 0x02u, 0x01u, 0x01u,
    };

    for (uint32_t i = 0u; i < len; i++) {
        const uint8_t *glyph = font_glyph((uint8_t)text[i]);
        uint32_t gx = start_x + i * GLYPH_W;
        uint32_t src_y = 0u, y_acc = 0u;
        for (uint32_t dy = 0u; dy < GLYPH_H; dy++) {
            uint8_t bits = glyph[src_y];
            uint32_t *dst =
                (uint32_t *)(VRAM_BASE + (uintptr_t)(start_y + dy) * DISPLAY_STRIDE) + gx;
            if (bits != 0u) {
                for (uint32_t dx = 0u; dx < GLYPH_W; dx++)
                    if (bits & X_MASK[dx])
                        dst[dx] = fg;
            }
            y_acc += 2u;
            if (y_acc >= 5u) {
                y_acc -= 5u;
                src_y++;
            }
        }
    }
    vram_flush();
}

void display_quiesce()
{
    mipi_dsim_set_video(false);
    rgbout_enable(false);

    mipi_dsim_send_short(0x05u, 0x28u, 0x00u);
    mipi_dsim_send_short(0x05u, 0x10u, 0x00u);
    timer_delay_us(120'000u);

    mipi_dsim_set_hs(false);
    mipi_dsim_quiesce();
    display_hw_off();
}

void display_init_with_work(void (*idle_work)())
{
    g_panel_info = (display_panel_info_t){};

    pmgr_ps_enable(PMGR_PS_PERIPH_RT_A);
    pmgr_ps_enable(PMGR_PS_PERIPH_RT_B);
    pmgr_ps_enable(PMGR_PS_CLCD_A);
    pmgr_ps_enable(PMGR_PS_CLCD_B);
    pmgr_ps_enable(PMGR_PS_MIPI_DSI);
    pmgr_clk_ensure_enabled(PMGR_CLK_VID0);
    pmgr_clk_ensure_enabled(PMGR_CLK_VID1);
    pmgr_clk_ensure_enabled(PMGR_CLK_DISP_DIV2);
    pmgr_clk_ensure_enabled(PMGR_CLK_MIPI);

    mipi_dsim_set_video(false);
    rgbout_enable(false);
    display_hw_off();
    timer_delay_us(15'000u);

    pmgr_ps_reset(PMGR_PS_CLCD_A, 10u);
    pmgr_ps_reset(PMGR_PS_CLCD_B, 10u);
    pmgr_ps_reset(PMGR_PS_MIPI_DSI, 10u);

    display_clear(0xff00'0000u);
    displaypipe_init_hw();
    displaypipe_set_ui_layer();
    display_configure_pixel_clocks();
    pinot_init(idle_work);
    rgbout_load_gamma_lut();
}

void display_init() { display_init_with_work(nullptr); }

bool display_get_panel_info(display_panel_info_t *out)
{
    if (!out || !g_panel_info.valid)
        return false;
    *out = g_panel_info;
    return true;
}
