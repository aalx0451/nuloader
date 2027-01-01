#include <display.h>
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

constexpr uint32_t IB_HDR_SIZE = 64u;
constexpr uint32_t IB_LZSS_N = 4096u;
constexpr uint32_t IB_LZSS_F = 18u;
constexpr uint32_t IB_TYPE_LZSS = 0x6c7a'7373u;
constexpr uint32_t IB_FMT_ARGB = 0x6172'6762u;
constexpr uint32_t IB_FMT_GREY = 0x6772'6579u;

typedef struct {
    display_read_fn_t read;
    void *ctx;
    uint32_t pos;
    uint32_t len;
    uint32_t rem;
} ib_reader_t;

typedef struct {
    int32_t start_x;
    int32_t start_y;
    int32_t img_w;
    int32_t img_h;
    int32_t rotate_deg;
    int32_t dx;
    int32_t dy;
    uint32_t bpp;
    uint32_t bg_rgb;
    uint32_t bg_alpha;
    uint32_t px_pos;
    uint8_t px[4];
} ib_draw_state_t;

[[gnu::section(".noinit")]] static uint8_t g_ibootim_in[4096];
[[gnu::section(".noinit")]] static uint8_t g_ibootim_ring[IB_LZSS_N];

static inline uint16_t ib_le16(const void *p)
{
    uint16_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static inline uint32_t ib_le32(const void *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static bool ib_next_byte(ib_reader_t *r, uint8_t *out)
{
    if (r->rem == 0u)
        return false;
    if (r->pos == r->len) {
        uint32_t want = (r->rem > sizeof(g_ibootim_in)) ? (uint32_t)sizeof(g_ibootim_in) : r->rem;
        uint32_t got = 0u;
        if (!r->read(r->ctx, g_ibootim_in, want, &got) || got == 0u || got > want)
            return false;
        r->pos = 0u;
        r->len = got;
    }
    *out = g_ibootim_in[r->pos++];
    r->rem--;
    return true;
}

static void ib_emit_byte(ib_draw_state_t *st, uint8_t byte)
{
    st->px[st->px_pos++] = byte;
    if (st->px_pos < st->bpp)
        return;
    st->px_pos = 0u;

    uint32_t rgbvalue;
    if (st->bpp == 4u) {
        rgbvalue = ib_le32(st->px);
    } else {
        uint32_t g = (uint32_t)st->px[0] | ((uint32_t)st->px[1] << 8);
        rgbvalue = (g << 16) | ((g & 0x00ffu) << 8) | (g & 0x00ffu);
    }

    if (rgbvalue == 0xffff'ffffu)
        rgbvalue = 0xff00'0000u;

    uint32_t b_alpha = rgbvalue >> 24;
    uint32_t out_rgb = st->bg_rgb;
    if (b_alpha != 0xffu && b_alpha != 0u) {
        out_rgb = (((((out_rgb & 0x00ff'00ffu) * b_alpha) + 0x00ff'00ffu) >> 8) & 0x00ff'00ffu) |
                  (((((out_rgb & 0x0000'ff00u) * b_alpha) + 0x0000'ff00u) >> 8) & 0x0000'ff00u);
        uint32_t ob = (out_rgb & 0xffu) + (rgbvalue & 0xffu);
        uint32_t og = ((out_rgb >> 8) & 0xffu) + ((rgbvalue >> 8) & 0xffu);
        uint32_t or_ = ((out_rgb >> 16) & 0xffu) + ((rgbvalue >> 16) & 0xffu);
        out_rgb = (((or_ > 0xffu) ? 0xffu : or_) << 16) | (((og > 0xffu) ? 0xffu : og) << 8) |
                  ((ob > 0xffu) ? 0xffu : ob);
    } else if (b_alpha == 0u) {
        out_rgb = rgbvalue;
    }

    uint32_t *dst =
        (uint32_t *)(VRAM_BASE + (uintptr_t)(uint32_t)st->dy * DISPLAY_STRIDE) + (uint32_t)st->dx;
    *dst = st->bg_alpha | (out_rgb & 0x00ff'ffffu);

    if (st->rotate_deg == 0) {
        if (++st->dx == st->start_x + st->img_w) {
            st->dx = st->start_x;
            st->dy++;
        }
    } else if (st->rotate_deg == 90) {
        if (++st->dy == st->start_y + st->img_h) {
            st->dy = st->start_y;
            st->dx--;
        }
    } else {
        if (--st->dy < st->start_y) {
            st->dy = st->start_y + st->img_h - 1;
            st->dx++;
        }
    }
}

bool display_draw_splash(display_read_fn_t read_fn,
                         void *ctx,
                         uint32_t file_size,
                         uint32_t bg,
                         int32_t rotate_deg)
{
    if (read_fn == nullptr || file_size < IB_HDR_SIZE)
        return false;

    ib_reader_t r = {
        .read = read_fn,
        .ctx = ctx,
        .rem = IB_HDR_SIZE,
    };

    uint8_t hdr[IB_HDR_SIZE];
    for (uint32_t i = 0u; i < IB_HDR_SIZE; i++) {
        if (!ib_next_byte(&r, &hdr[i]))
            return false;
    }

    uint32_t type = ib_le32(hdr + 12u);
    uint32_t fmt = ib_le32(hdr + 16u);
    uint16_t w = ib_le16(hdr + 20u);
    uint16_t h = ib_le16(hdr + 22u);
    int16_t h_off = (int16_t)ib_le16(hdr + 24u);
    int16_t v_off = (int16_t)ib_le16(hdr + 26u);
    uint32_t data_len = ib_le32(hdr + 28u);

    uint32_t bpp = (fmt == IB_FMT_ARGB) ? 4u : (fmt == IB_FMT_GREY) ? 2u : 0u;
    if (memcmp(hdr, "iBootIm", 8u) != 0 || type != IB_TYPE_LZSS || bpp == 0u || w == 0u || h == 0u)
        return false;

    uint32_t avail = file_size - IB_HDR_SIZE;
    uint32_t comp_len = (data_len != 0u) ? data_len : avail;
    if (comp_len == 0u || comp_len > avail)
        return false;

    int32_t img_w, img_h, off_x, off_y;
    if (rotate_deg == 0) {
        img_w = (int32_t)w;
        img_h = (int32_t)h;
        off_x = (int32_t)h_off;
        off_y = (int32_t)v_off;
    } else if (rotate_deg == 90 || rotate_deg == -90) {
        img_w = (int32_t)h;
        img_h = (int32_t)w;
        off_x = (int32_t)v_off * ((rotate_deg == 90) ? -1 : 1);
        off_y = (int32_t)h_off * ((rotate_deg == 90) ? 1 : -1);
    } else {
        return false;
    }

    int32_t start_x = (((int32_t)DISPLAY_WIDTH - img_w) / 2) + off_x;
    int32_t start_y = (((int32_t)DISPLAY_HEIGHT - img_h) / 2) + off_y;
    if (start_x < 0 || start_y < 0 || start_x + img_w > (int32_t)DISPLAY_WIDTH ||
        start_y + img_h > (int32_t)DISPLAY_HEIGHT) {
        return false;
    }

    uint32_t bg_rgb = bg & 0x00ff'ffffu;
    uint32_t bg_alpha = bg & 0xff00'0000u;

    display_clear(bg_alpha | bg_rgb);

    ib_draw_state_t st = {
        .start_x = start_x,
        .start_y = start_y,
        .img_w = img_w,
        .img_h = img_h,
        .rotate_deg = rotate_deg,
        .dx = (rotate_deg == 90) ? (start_x + img_w - 1) : start_x,
        .dy = (rotate_deg == -90) ? (start_y + img_h - 1) : start_y,
        .bpp = bpp,
        .bg_rgb = bg_rgb,
        .bg_alpha = bg_alpha,
    };

    memset_explicit(g_ibootim_ring, ' ', IB_LZSS_N);
    r.rem = comp_len;

    uint32_t total_bytes = (uint32_t)w * (uint32_t)h * bpp;
    uint32_t ring_pos = IB_LZSS_N - IB_LZSS_F;
    uint32_t flags = 0u;
    uint32_t out_bytes = 0u;

    while (out_bytes < total_bytes) {
        flags >>= 1;
        if ((flags & 0x100u) == 0u) {
            uint8_t fb = 0u;
            if (!ib_next_byte(&r, &fb))
                break;
            flags = (uint32_t)fb | 0xff00u;
        }
        if (flags & 1u) {
            uint8_t b = 0u;
            if (!ib_next_byte(&r, &b))
                break;
            g_ibootim_ring[ring_pos] = b;
            ring_pos = (ring_pos + 1u) & (IB_LZSS_N - 1u);
            ib_emit_byte(&st, b);
            out_bytes++;
        } else {
            uint8_t lo = 0u, hi = 0u;
            if (!ib_next_byte(&r, &lo) || !ib_next_byte(&r, &hi))
                break;
            uint32_t off = (uint32_t)lo | (((uint32_t)hi & 0xf0u) << 4);
            uint32_t mlen = ((uint32_t)hi & 0x0fu) + 3u;
            for (uint32_t k = 0u; k < mlen && out_bytes < total_bytes; k++) {
                uint8_t b = g_ibootim_ring[(off + k) & (IB_LZSS_N - 1u)];
                g_ibootim_ring[ring_pos] = b;
                ring_pos = (ring_pos + 1u) & (IB_LZSS_N - 1u);
                ib_emit_byte(&st, b);
                out_bytes++;
            }
        }
    }

    vram_flush();
    return out_bytes == total_bytes;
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
