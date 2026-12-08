#include <display.h>
#include <gpio.h>
#include <hw_regs.h>
#include <mipi.h>
#include <mmio.h>
#include <pmgr.h>
#include <timer.h>

constexpr uint32_t RGBOUT_TIMEOUT_US = 100'000u;

static display_panel_info_t g_panel_info;

static inline void vram_write32(uintptr_t offset, uint32_t val)
{
    *(volatile uint32_t *)(VRAM_BASE + offset) = val;
}

static void display_configure_pixel_clocks(void)
{
    pmgr_clk_ensure_enabled(PMGR_CLK_VID0);
    pmgr_clk_ensure_enabled(PMGR_CLK_VID1);
    pmgr_clk_ensure_enabled(PMGR_CLK_DISP_DIV2);

    uint32_t pll3_hz = pmgr_get_pll3_freq();
    if (pll3_hz < DISPLAY_PIXCLK_HZ) {
        return;
    }

    uint32_t total_div = pll3_hz / DISPLAY_PIXCLK_HZ;
    if (total_div == 0u) {
        total_div = 1u;
    }

    uint32_t div1 = 31u;
    while (div1 >= 2u && (total_div % div1) != 0u) {
        div1--;
    }
    if (div1 < 2u) {
        div1 = 1u;
    }

    uint32_t div2 = total_div / div1;
    if (div2 == 0u) {
        div2 = 1u;
    }

    pmgr_clk_set_div(PMGR_CLK_VID1, div1);
    pmgr_clk_set_div(PMGR_CLK_DISP_DIV2, div2);
}

static void rgbout_enable(bool enable)
{
    auto val = mmio_read32(RGBOUT_BASE + RGBOUT_REG_EN);
    if (enable) {
        mmio_write32(RGBOUT_BASE + RGBOUT_REG_EN, val | 1u);
    } else {
        mmio_write32(RGBOUT_BASE + RGBOUT_REG_EN, val & ~1u);
        auto timeout = timer_timeout_start_us(RGBOUT_TIMEOUT_US);
        while (!timer_timeout_expired(timeout)) {
            if ((mmio_read32(RGBOUT_BASE + RGBOUT_REG_EN) & 2u) != 0u) {
                break;
            }
        }
    }
}

static void rgbout_load_gamma_lut(void)
{
    for (uint32_t bank = 0x14000u; bank <= 0x16000u; bank += 0x1000u) {
        mmio_write32(RGBOUT_BASE + RGBOUT_REG_GAMMA_ADDR, 0u);
        mmio_write32(RGBOUT_BASE + RGBOUT_REG_GAMMA_ADDR, bank);
        for (uint32_t i = 0u; i < 256u; i++) {
            uint32_t c0 = i * 4u;
            uint32_t c1 = (i == 255u) ? 0x3ffu : ((i + 1u) * 4u);
            mmio_write32(RGBOUT_BASE + RGBOUT_REG_GAMMA_DATA, 0x8000'0000u | (c0 << 10) | c1);
        }
    }
    mmio_write32(RGBOUT_BASE + RGBOUT_REG_GAMMA_ADDR, 0u);
    mmio_write32(RGBOUT_BASE + RGBOUT_REG_GAMMA_EN, 1u);
}

static void displaypipe_init_hw(void)
{
    mmio_write32(DP_BASE + DP_REG_INTR_CLR, 0xffff'ffffu);

    auto ctl = mmio_read32(DP_BASE + DP_REG_CTL);
    ctl = (ctl & ~((7u << 8) | (0x7ffu << 16))) | 0x10u | (1u << 8) | (DISPLAY_WIDTH << 16);
    mmio_write32(DP_BASE + DP_REG_CTL, ctl);

    mmio_write32(DP_BASE + DP_REG_SIZE, (DISPLAY_WIDTH << 16) | DISPLAY_HEIGHT);
    mmio_write32(DP_BASE + DP_REG_TUNABLE_205C, 0x0180'01f0u);
    mmio_write32(DP_BASE + DP_REG_TUNABLE_2060, 0x0000'0100u);
    mmio_write32(DP_BASE + DP_REG_TUNABLE_105C, 0x0040'0001u);
    mmio_write32(DP_BASE + DP_REG_TUNABLE_2068, 0x0000'1000u);
    mmio_write32(DP_BASE + DP_REG_TUNABLE_2078, 0x0000'1000u);
    mmio_write32(DP_BASE + DP_REG_TUNABLE_2088, 0x0000'1000u);
    mmio_write32(DP_BASE + DP_REG_UNDERRUN_COLOR, 0x8000'0000u);

    mmio_write32(RGBOUT_BASE + RGBOUT_REG_CTL, 0x100u);
    auto timeout = timer_timeout_start_us(RGBOUT_TIMEOUT_US);
    while (!timer_timeout_expired(timeout)) {
        if ((mmio_read32(RGBOUT_BASE + RGBOUT_REG_CTL) & 0x100u) == 0u) {
            break;
        }
    }
    timer_delay_us(1'000u);

    mmio_write32(RGBOUT_BASE + RGBOUT_REG_CTL, 4u);
    mmio_write32(RGBOUT_BASE + RGBOUT_REG_CFG, 3u);
    mmio_write32(RGBOUT_BASE + RGBOUT_REG_UNK_14, 0x8000'0001u);
    mmio_write32(RGBOUT_BASE + RGBOUT_REG_UNK_18, 0x0002'0408u);

    mmio_write32(DPLINK_BASE + DPLINK_REG_CFG, 0x0000'0042u);
    mmio_write32(DPLINK_BASE + DPLINK_REG_UNK_10, 0u);
    mmio_write32(DPLINK_BASE + DPLINK_REG_CTL, mmio_read32(DPLINK_BASE + DPLINK_REG_CTL) | 1u);

    mmio_write32(RGBOUT_BASE + RGBOUT_REG_EN, 0u);
    mmio_write32(RGBOUT_BASE + RGBOUT_REG_POL, 0u);

    uint32_t vtiming =
        ((DISPLAY_VFP - 1u) << 20) | ((DISPLAY_VBP - 1u) << 10) | (DISPLAY_VSYNC - 1u);
    mmio_write32(RGBOUT_BASE + RGBOUT_REG_VTIMING, vtiming | 0x4000'0000u);
    mmio_write32(RGBOUT_BASE + RGBOUT_REG_VTIMING, vtiming);

    uint32_t htiming =
        ((DISPLAY_HFP - 1u) << 16) | ((DISPLAY_HBP - 1u) << 8) | (DISPLAY_HSYNC - 1u);
    mmio_write32(RGBOUT_BASE + RGBOUT_REG_HTIMING, htiming);
    mmio_write32(RGBOUT_BASE + RGBOUT_REG_ACTIVESIZE,
                 ((DISPLAY_WIDTH - 1u) << 16) | (DISPLAY_HEIGHT - 1u));
}

static void displaypipe_set_ui_layer(void)
{
    uint32_t wh = (DISPLAY_WIDTH << 16) | DISPLAY_HEIGHT;

    mmio_write32(DP_BASE + DP_REG_UI0_MMU_EN, 0u);
    mmio_write32(DP_BASE + DP_REG_UI0_FMT, 1u);
    mmio_write32(DP_BASE + DP_REG_UI0_ADDR, (uint32_t)VRAM_BASE);
    mmio_write32(DP_BASE + DP_REG_UI0_STRIDE, (DISPLAY_STRIDE & ~0x3fu) | 2u);
    mmio_write32(DP_BASE + DP_REG_UI0_SRC_XY, 0u);
    mmio_write32(DP_BASE + DP_REG_UI0_SRC_SIZE, wh);
    mmio_write32(DP_BASE + DP_REG_UI0_DST_XY, 0u);
    mmio_write32(DP_BASE + DP_REG_UI0_DST_SIZE, wh);
    mmio_write32(DP_BASE + DP_REG_UI0_UNK_405C, 1u);
    mmio_write32(DP_BASE + DP_REG_UI0_UNK_4094, 0u);
    mmio_write32(DP_BASE + DP_REG_UI0_SCALE_X_OFF, 0u);
    mmio_write32(DP_BASE + DP_REG_UI0_SCALE_Y_OFF, 0u);
    mmio_write32(DP_BASE + DP_REG_UI0_SCALE_X, 0x0010'0000u);
    mmio_write32(DP_BASE + DP_REG_UI0_SCALE_Y, 0x0010'0000u);
    mmio_write32(DP_BASE + DP_REG_UI0_UNK_4060, 0u);
    mmio_write32(DP_BASE + DP_REG_UI0_CLIP_SIZE, wh);
    mmio_write32(DP_BASE + DP_REG_BLEND_CTL, 0xffff'0202u);
    mmio_write32(DP_BASE + DP_REG_ENAB, mmio_read32(DP_BASE + DP_REG_ENAB) | 0x100u);
}

static void pinot_read_panel_id(void)
{
    uint8_t raw[15] = {};
    uint32_t len = (uint32_t)sizeof(raw);
    if (!mipi_dsim_read_long(0x14u, 0xa1u, 0x00u, raw, &len) || len < 4u) {
        return;
    }

    uint32_t pid = ((uint32_t)raw[0] << 24) | ((uint32_t)raw[1] << 16) |
                   ((uint32_t)(raw[3] & 0xf0u) << 8) | ((uint32_t)(raw[2] & 0xf0u) << 4) |
                   ((uint32_t)(raw[3] & 0x07u) << 3) | ((uint32_t)(raw[2] & 0x07u)) |
                   ((uint32_t)(raw[2] & 0x08u) << 4) | ((uint32_t)(raw[3] & 0x08u) << 3);

    g_panel_info.panel_id = pid;
    g_panel_info.default_color = (((raw[3] >> 3) & 1u) != 0u) ? 0x0000'0000u : 0x00ff'ffffu;
    g_panel_info.backlight_cal = (len >= 6u) ? (uint32_t)raw[5] : 0u;
    g_panel_info.dot_pitch = 0x84u;
    for (uint32_t i = 0u; i < (uint32_t)sizeof(raw); i++) {
        g_panel_info.raw_panel_id[i] = raw[i];
    }
    g_panel_info.valid = (pid != 0u);
}

static void pinot_init(void)
{
    gpio_write(GPIO_PIN_LCD_RESET, false);
    gpio_write(GPIO_PIN_LCD_LDO, true);

    uint64_t t_ldo = timer_ticks();
    timer_delay_us(100u);

    mipi_dsim_init();

    while ((timer_ticks() - t_ldo) < (10'000ull * TIMER_TICKS_PER_US)) {
        __asm__ volatile("nop");
    }

    gpio_write(GPIO_PIN_LCD_RESET, true);
    timer_delay_us(7'000u);

    mipi_dsim_send_short(0x05u, 0x11u, 0x00u);
    timer_delay_us(12u);

    mipi_dsim_set_hs(true);
    timer_delay_us(25'000u);

    pinot_read_panel_id();

    rgbout_enable(true);
    timer_delay_us(100'000u);

    mipi_dsim_send_short(0x05u, 0x29u, 0x00u);
    mipi_dsim_set_video(true);
    timer_delay_us(10'000u);
}

void display_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t argb)
{
    if (x >= DISPLAY_WIDTH || y >= DISPLAY_HEIGHT) {
        return;
    }
    uint32_t x_end = x + w;
    uint32_t y_end = y + h;
    if (x_end > DISPLAY_WIDTH) {
        x_end = DISPLAY_WIDTH;
    }
    if (y_end > DISPLAY_HEIGHT) {
        y_end = DISPLAY_HEIGHT;
    }

    for (uint32_t py = y; py < y_end; py++) {
        uintptr_t row = (uintptr_t)py * DISPLAY_STRIDE;
        for (uint32_t px = x; px < x_end; px++) {
            vram_write32(row + (uintptr_t)px * 4u, argb);
        }
    }
    mmio_barrier();
    __asm__ volatile("dsb sy" ::: "memory");
}

void display_clear(uint32_t argb)
{
    display_fill_rect(0u, 0u, DISPLAY_WIDTH, DISPLAY_HEIGHT, argb);
}

void display_quiesce(void)
{
    mipi_dsim_set_video(false);
    rgbout_enable(false);

    mipi_dsim_send_short(0x05u, 0x28u, 0x00u);
    mipi_dsim_send_short(0x05u, 0x10u, 0x00u);
    timer_delay_us(120'000u);

    mipi_dsim_set_hs(false);
    mipi_dsim_quiesce();

    mmio_write32(DP_BASE + DP_REG_ENAB, 0u);
    mmio_write32(DP_BASE + DP_REG_UI0_MMU_EN, 0u);

    gpio_write(GPIO_PIN_LCD_RESET, false);
    gpio_write(GPIO_PIN_LCD_LDO, false);
}

void display_init(void)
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
    mmio_write32(DP_BASE + DP_REG_ENAB, 0u);
    mmio_write32(DP_BASE + DP_REG_UI0_MMU_EN, 0u);
    gpio_write(GPIO_PIN_LCD_RESET, false);
    gpio_write(GPIO_PIN_LCD_LDO, false);
    timer_delay_us(15'000u);

    pmgr_ps_reset(PMGR_PS_CLCD_A, 10u);
    pmgr_ps_reset(PMGR_PS_CLCD_B, 10u);
    pmgr_ps_reset(PMGR_PS_MIPI_DSI, 10u);

    display_clear(0xff00'0000u);

    displaypipe_init_hw();
    displaypipe_set_ui_layer();
    display_configure_pixel_clocks();
    pinot_init();
    rgbout_load_gamma_lut();
}

bool display_get_panel_info(display_panel_info_t *out)
{
    if (!out || !g_panel_info.valid) {
        return false;
    }
    *out = g_panel_info;
    return true;
}
