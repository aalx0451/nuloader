#include <hw_regs.h>
#include <mipi.h>
#include <mmio.h>
#include <pmgr.h>
#include <timer.h>

constexpr uint32_t MIPI_TIMEOUT_US = 100'000u;

[[gnu::always_inline]] static inline uint32_t mipi_rd(uint32_t reg)
{
    return mmio_read32(MIPI_BASE + reg);
}
[[gnu::always_inline]] static inline void mipi_wr(uint32_t reg, uint32_t val)
{
    mmio_write32(MIPI_BASE + reg, val);
}
[[gnu::always_inline]] static inline void mipi_set(uint32_t reg, uint32_t bits)
{
    mipi_wr(reg, mipi_rd(reg) | bits);
}
[[gnu::always_inline]] static inline void mipi_clr(uint32_t reg, uint32_t bits)
{
    mipi_wr(reg, mipi_rd(reg) & ~bits);
}

static bool mipi_wait(uint32_t reg, uint32_t mask, uint32_t target)
{
    for (auto t = timer_timeout_start_us(MIPI_TIMEOUT_US); !timer_timeout_expired(t);)
        if ((mipi_rd(reg) & mask) == target)
            return true;
    return false;
}

void mipi_dsim_init()
{
    pmgr_ps_enable(PMGR_PS_MIPI_DSI);
    pmgr_clk_ensure_enabled(PMGR_CLK_MIPI);

    mipi_wr(MIPI_REG_CLKCTRL, 0x1a00'0004u);
    mipi_wr(MIPI_REG_PLLCTRL, 0x0600'0000u);
    mipi_wr(MIPI_REG_SWRST, 1u);
    mipi_wait(MIPI_REG_STATUS, 0x0010'0000u, 0x0010'0000u);

    mipi_wr(MIPI_REG_MDRESOL, (DISPLAY_HEIGHT << 16) | DISPLAY_WIDTH);
    mipi_wr(MIPI_REG_MVPORCH, 0xd000'0000u | (DISPLAY_VBP << 16) | DISPLAY_VFP);
    mipi_wr(MIPI_REG_MSYNC, DISPLAY_VSYNC << 22);
    mipi_wr(MIPI_REG_MHPORCH, 0x000f'000eu);
    mipi_set(MIPI_REG_MSYNC, 1u);
    mipi_wr(MIPI_REG_SDRESOL, 0x0au);
    mipi_wr(MIPI_REG_CONFIG, 0x0780'507fu);
    mipi_set(MIPI_REG_CLKCTRL, 0x01f8'0000u);

    mipi_wr(MIPI_REG_FIFO_44, 0x1fu);
    mipi_wr(MIPI_REG_FIFO_40, 0x1ffu);

    mipi_wr(MIPI_REG_ESCMODE, 0x0010'0080u);
    timer_delay_us(1'000u);

    mipi_clr(MIPI_REG_ESCMODE, 0x0010'0000u);
    mipi_wait(MIPI_REG_STATUS, 0x10fu, 0x10fu);

    mipi_wr(MIPI_REG_ESCMODE, 0x8au);
    mipi_wait(MIPI_REG_STATUS, 0x2f0u, 0x2f0u);

    mipi_set(MIPI_REG_CONFIG, 0x7eu);
    mipi_set(MIPI_REG_CLKCTRL, 0x00f0'0000u);

    mipi_set(MIPI_REG_ESCMODE, 5u);
    mipi_wait(MIPI_REG_STATUS, 0x2f0u, 0u);

    mipi_clr(MIPI_REG_ESCMODE, 5u);
    timer_delay_us(1'000u);

    mipi_clr(MIPI_REG_ESCMODE, 0xau);
    mipi_wait(MIPI_REG_STATUS, 0x10fu, 0x10fu);
}

void mipi_dsim_set_hs(bool enable)
{
    if (enable)
        mipi_set(MIPI_REG_CLKCTRL, 0x8000'0000u);
    else
        mipi_clr(MIPI_REG_CLKCTRL, 0x8000'0000u);
    mipi_wait(MIPI_REG_STATUS, 0x400u, enable ? 0x400u : 0u);
}

void mipi_dsim_set_video(bool enable)
{
    if (enable)
        mipi_set(MIPI_REG_MDRESOL, 0x8000'0000u);
    else
        mipi_clr(MIPI_REG_MDRESOL, 0x8000'0000u);
}

void mipi_dsim_quiesce()
{
    mipi_wr(MIPI_REG_CLKCTRL, 0u);
    mipi_wr(MIPI_REG_CONFIG, 0u);
    mipi_clr(MIPI_REG_PLLCTRL, 0x0080'0000u);
    mipi_wr(MIPI_REG_SWRST, 1u);
    (void)mipi_wait(MIPI_REG_STATUS, 0x0010'0000u, 0x0010'0000u);
}

bool mipi_dsim_send_short(uint8_t type, uint8_t d0, uint8_t d1)
{
    if (!mipi_wait(MIPI_REG_FIFO_44, 0x0050'0000u, 0x0050'0000u))
        return false;
    mipi_wr(MIPI_REG_PKTHDR, ((uint32_t)type & 0x3fu) | ((uint32_t)d0 << 8) | ((uint32_t)d1 << 16));
    if (!mipi_wait(MIPI_REG_FIFO_44, 0x0050'0000u, 0x0050'0000u))
        return false;
    timer_delay_us(50u);
    return true;
}

bool mipi_dsim_read_long(uint8_t type, uint8_t d0, uint8_t d1, uint8_t *buf, uint32_t *in_out_len)
{
    if (buf == nullptr || in_out_len == nullptr || *in_out_len == 0u)
        return false;
    uint32_t maxlen = *in_out_len;

    for (uint32_t i = 0u; i < 64u && (mipi_rd(MIPI_REG_FIFO_44) & 0x0100'0000u) == 0u; i++)
        (void)mipi_rd(MIPI_REG_RXFIFO);

    mipi_wr(MIPI_REG_INTSRC, 0xffff'ffffu);
    if (!mipi_dsim_send_short(type, d0, d1))
        return false;

    auto rx_t = timer_timeout_start_us(250'000u);
    bool got_rx = false;
    while (!timer_timeout_expired(rx_t)) {
        uint32_t st = mipi_rd(MIPI_REG_INTSRC);
        if ((st & 0x0021'0000u) != 0u)
            return false;
        if ((st & 0x0004'0000u) != 0u) {
            got_rx = true;
            break;
        }
    }
    if (!got_rx || !mipi_wait(MIPI_REG_FIFO_44, 0x0100'0000u, 0u))
        return false;

    uint32_t hdr = mipi_rd(MIPI_REG_RXFIFO), rsp = hdr & 0x3fu;
    if (rsp != 0x1au && rsp != 0x1cu)
        return false;

    uint32_t len = (hdr >> 8) & 0xffffu;
    uint32_t word = 0u;
    auto data_t = timer_timeout_start_us(250'000u);
    for (uint32_t i = 0u; i < len; i++) {
        if ((i & 3u) == 0u) {
            bool ready = false;
            while (!timer_timeout_expired(data_t)) {
                if ((mipi_rd(MIPI_REG_FIFO_44) & 0x0100'0000u) == 0u) {
                    ready = true;
                    break;
                }
            }
            if (!ready)
                return false;
            word = mipi_rd(MIPI_REG_RXFIFO);
        }
        if (i < maxlen)
            buf[i] = (uint8_t)(word & 0xffu);
        word >>= 8;
    }
    if (len < maxlen)
        *in_out_len = len;
    return true;
}
