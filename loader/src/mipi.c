#include <hw_regs.h>
#include <mipi.h>
#include <mmio.h>
#include <pmgr.h>
#include <timer.h>

constexpr uint32_t MIPI_TIMEOUT_US = 100'000u;

static bool mipi_wait_status(uint32_t mask, uint32_t target)
{
    auto timeout = timer_timeout_start_us(MIPI_TIMEOUT_US);
    while (!timer_timeout_expired(timeout)) {
        if ((mmio_read32(MIPI_BASE + MIPI_REG_STATUS) & mask) == target) {
            return true;
        }
    }
    return false;
}

void mipi_dsim_init(void)
{
    pmgr_ps_enable(PMGR_PS_MIPI_DSI);
    pmgr_clk_ensure_enabled(PMGR_CLK_MIPI);

    mmio_write32(MIPI_BASE + MIPI_REG_CLKCTRL, 0x1a00'0004u);
    mmio_write32(MIPI_BASE + MIPI_REG_PLLCTRL, 0x0600'0000u);
    mmio_write32(MIPI_BASE + MIPI_REG_SWRST, 1u);

    mipi_wait_status(0x0010'0000u, 0x0010'0000u);

    mmio_write32(MIPI_BASE + MIPI_REG_MDRESOL, (DISPLAY_HEIGHT << 16) | DISPLAY_WIDTH);
    mmio_write32(MIPI_BASE + MIPI_REG_MVPORCH, 0xd000'0000u | (DISPLAY_VBP << 16) | DISPLAY_VFP);
    mmio_write32(MIPI_BASE + MIPI_REG_MSYNC, DISPLAY_VSYNC << 22);
    mmio_write32(MIPI_BASE + MIPI_REG_MHPORCH, 0x000f'000eu);
    mmio_write32(MIPI_BASE + MIPI_REG_MSYNC, mmio_read32(MIPI_BASE + MIPI_REG_MSYNC) | 1u);
    mmio_write32(MIPI_BASE + MIPI_REG_SDRESOL, 0x0au);
    mmio_write32(MIPI_BASE + MIPI_REG_CONFIG, 0x0780'507fu);
    mmio_write32(MIPI_BASE + MIPI_REG_CLKCTRL,
                 mmio_read32(MIPI_BASE + MIPI_REG_CLKCTRL) | 0x01f8'0000u);

    mmio_write32(MIPI_BASE + MIPI_REG_FIFO_44, 0x1fu);
    mmio_write32(MIPI_BASE + MIPI_REG_FIFO_40, 0x1ffu);

    mmio_write32(MIPI_BASE + MIPI_REG_ESCMODE, 0x0010'0080u);
    timer_delay_us(1'000u);

    mmio_write32(MIPI_BASE + MIPI_REG_ESCMODE,
                 mmio_read32(MIPI_BASE + MIPI_REG_ESCMODE) & ~0x0010'0000u);
    mipi_wait_status(0x10fu, 0x10fu);

    mmio_write32(MIPI_BASE + MIPI_REG_ESCMODE, 0x8au);
    mipi_wait_status(0x2f0u, 0x2f0u);

    mmio_write32(MIPI_BASE + MIPI_REG_CONFIG,
                 (mmio_read32(MIPI_BASE + MIPI_REG_CONFIG) & ~0x7eu) | 0x7eu);
    mmio_write32(MIPI_BASE + MIPI_REG_CLKCTRL,
                 (mmio_read32(MIPI_BASE + MIPI_REG_CLKCTRL) & ~0x00f0'0000u) | 0x00f0'0000u);

    mmio_write32(MIPI_BASE + MIPI_REG_ESCMODE, mmio_read32(MIPI_BASE + MIPI_REG_ESCMODE) | 5u);
    mipi_wait_status(0x2f0u, 0u);

    mmio_write32(MIPI_BASE + MIPI_REG_ESCMODE, mmio_read32(MIPI_BASE + MIPI_REG_ESCMODE) & ~5u);
    timer_delay_us(1'000u);

    mmio_write32(MIPI_BASE + MIPI_REG_ESCMODE, mmio_read32(MIPI_BASE + MIPI_REG_ESCMODE) & ~0xau);
    mipi_wait_status(0x10fu, 0x10fu);
}

void mipi_dsim_set_hs(bool enable)
{
    auto val = mmio_read32(MIPI_BASE + MIPI_REG_CLKCTRL);
    if (enable) {
        mmio_write32(MIPI_BASE + MIPI_REG_CLKCTRL, val | 0x8000'0000u);
        mipi_wait_status(0x400u, 0x400u);
    } else {
        mmio_write32(MIPI_BASE + MIPI_REG_CLKCTRL, val & ~0x8000'0000u);
        mipi_wait_status(0x400u, 0u);
    }
}

void mipi_dsim_set_video(bool enable)
{
    auto val = mmio_read32(MIPI_BASE + MIPI_REG_MDRESOL);
    if (enable) {
        mmio_write32(MIPI_BASE + MIPI_REG_MDRESOL, val | 0x8000'0000u);
    } else {
        mmio_write32(MIPI_BASE + MIPI_REG_MDRESOL, val & ~0x8000'0000u);
    }
}

void mipi_dsim_quiesce(void)
{
    mmio_write32(MIPI_BASE + MIPI_REG_CLKCTRL, 0u);
    mmio_write32(MIPI_BASE + MIPI_REG_CONFIG, 0u);
    mmio_write32(MIPI_BASE + MIPI_REG_PLLCTRL,
                 mmio_read32(MIPI_BASE + MIPI_REG_PLLCTRL) & ~0x0080'0000u);
    mmio_write32(MIPI_BASE + MIPI_REG_SWRST, 1u);
}

bool mipi_dsim_send_short(uint8_t type, uint8_t d0, uint8_t d1)
{
    uint32_t hdr = ((uint32_t)type & 0x3fu) | ((uint32_t)d0 << 8) | ((uint32_t)d1 << 16);
    mmio_write32(MIPI_BASE + MIPI_REG_PKTHDR, hdr);

    auto timeout = timer_timeout_start_us(MIPI_TIMEOUT_US);
    while (!timer_timeout_expired(timeout)) {
        uint32_t fc = mmio_read32(MIPI_BASE + MIPI_REG_FIFO_44);
        if ((fc & 0x0050'0000u) == 0x0050'0000u) {
            timer_delay_us(50u);
            return true;
        }
    }
    return false;
}

static bool mipi_wait_rx_nonempty(void)
{
    auto timeout = timer_timeout_start_us(MIPI_TIMEOUT_US);
    while (!timer_timeout_expired(timeout)) {
        if ((mmio_read32(MIPI_BASE + MIPI_REG_FIFO_44) & 0x0100'0000u) == 0u) {
            return true;
        }
    }
    return false;
}

bool mipi_dsim_read_long(uint8_t type, uint8_t d0, uint8_t d1, uint8_t *buf, uint32_t *in_out_len)
{
    if (buf == nullptr || in_out_len == nullptr || *in_out_len == 0u) {
        return false;
    }
    uint32_t maxlen = *in_out_len;

    mmio_write32(MIPI_BASE + MIPI_REG_INTSRC, 0xffff'ffffu);
    if (!mipi_dsim_send_short(type, d0, d1)) {
        return false;
    }

    bool got_rx = false;
    for (uint32_t tries = 0u; tries < 5u; tries++) {
        uint32_t st = mmio_read32(MIPI_BASE + MIPI_REG_INTSRC);
        if ((st & 0x0021'0000u) != 0u) {
            return false;
        }
        if ((st & 0x0004'0000u) != 0u) {
            got_rx = true;
            break;
        }
        timer_delay_us(50'000u);
    }
    if (!got_rx || !mipi_wait_rx_nonempty()) {
        return false;
    }

    uint32_t hdr = mmio_read32(MIPI_BASE + MIPI_REG_RXFIFO);
    uint32_t rsp = hdr & 0x3fu;
    if (rsp != 0x1au && rsp != 0x1cu) {
        return false;
    }

    uint32_t len = (hdr >> 8) & 0xffffu;
    if (len < maxlen) {
        *in_out_len = len;
    }

    uint32_t word = 0u;
    for (uint32_t i = 0u; i < len; i++) {
        if ((i & 3u) == 0u) {
            if (!mipi_wait_rx_nonempty()) {
                return false;
            }
            word = mmio_read32(MIPI_BASE + MIPI_REG_RXFIFO);
        }
        if (i < maxlen) {
            buf[i] = (uint8_t)(word & 0xffu);
        }
        word >>= 8;
    }

    return true;
}
