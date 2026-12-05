#include <hw_regs.h>
#include <mmio.h>
#include <pmgr.h>
#include <timer.h>

constexpr uint32_t PMGR_TIMEOUT_US = 50'000u;

static inline uintptr_t pmgr_ps_addr(uint32_t ps_id)
{
    return PMGR_BASE + PMGR_PS_OFFSET + (uintptr_t)ps_id * 4u;
}

static inline uintptr_t pmgr_clk_addr(uint32_t clk_id)
{
    return PMGR_BASE + PMGR_CLK_OFFSET + (uintptr_t)clk_id * 4u;
}

bool pmgr_ps_enable(uint32_t ps_id)
{
    auto addr = pmgr_ps_addr(ps_id);
    auto val = mmio_read32(addr);

    val = (val & ~PMGR_PS_CLEAR_MASK) | PMGR_PS_ACTIVE;
    mmio_write32(addr, val);

    auto timeout = timer_timeout_start_us(PMGR_TIMEOUT_US);
    while (!timer_timeout_expired(timeout)) {
        auto s = mmio_read32(addr);
        if (((s ^ (s >> PMGR_PS_ACTUAL_SHIFT)) & PMGR_PS_TARGET_MASK) == 0u) {
            return true;
        }
    }
    return false;
}

bool pmgr_clk_enable(uint32_t clk_id)
{
    auto addr = pmgr_clk_addr(clk_id);
    auto val = mmio_read32(addr);
    mmio_write32(addr, val | PMGR_CLK_ENABLE);

    auto timeout = timer_timeout_start_us(PMGR_TIMEOUT_US);
    while (!timer_timeout_expired(timeout)) {
        if ((mmio_read32(addr) & PMGR_CLK_PENDING) == 0u) {
            return true;
        }
    }
    return false;
}

void pmgr_ps_reset(uint32_t ps_id, uint32_t pulse_us)
{
    auto addr = pmgr_ps_addr(ps_id);
    auto val = mmio_read32(addr);

    mmio_write32(addr, val | PMGR_PS_RESET);
    timer_delay_us(pulse_us);
    mmio_write32(addr, val);
}

bool pmgr_clk_ensure_enabled(uint32_t clk_id)
{
    auto addr = pmgr_clk_addr(clk_id);
    auto val = mmio_read32(addr);
    if ((val & PMGR_CLK_DIV_MASK) == 0u) {
        val |= 1u;
    }
    mmio_write32(addr, val | PMGR_CLK_ENABLE);

    auto timeout = timer_timeout_start_us(PMGR_TIMEOUT_US);
    while (!timer_timeout_expired(timeout)) {
        if ((mmio_read32(addr) & PMGR_CLK_PENDING) == 0u) {
            return true;
        }
    }
    return false;
}

bool pmgr_clk_set_div(uint32_t clk_id, uint32_t div)
{
    auto addr = pmgr_clk_addr(clk_id);
    auto val = mmio_read32(addr);
    uint32_t clamped = div & PMGR_CLK_DIV_MASK;
    if (clamped == 0u) {
        clamped = 1u;
    }

    val = (val & ~PMGR_CLK_DIV_MASK) | clamped | PMGR_CLK_ENABLE;
    mmio_write32(addr, val);

    auto timeout = timer_timeout_start_us(PMGR_TIMEOUT_US);
    while (!timer_timeout_expired(timeout)) {
        if ((mmio_read32(addr) & PMGR_CLK_PENDING) == 0u) {
            return true;
        }
    }
    return false;
}

uint32_t pmgr_get_pll3_freq(void)
{
    auto reg = mmio_read32(PMGR_BASE + PMGR_PLL3_OFFSET);
    if ((reg & PMGR_PLL_ENABLE) == 0u) {
        return 0u;
    }
    if ((reg & PMGR_PLL_BYPASS_MASK) != 0u) {
        return PMGR_PLL_BYPASS_HZ;
    }

    uint32_t m = (reg >> 3) & 0x3ffu;
    uint32_t p = (reg >> 14) & 0x3fu;
    uint32_t s = reg & 0x7u;
    if (p == 0u) {
        return 0u;
    }

    uint64_t f = ((uint64_t)m * PMGR_PLL_REF_HZ) / p;
    return (uint32_t)(f >> s);
}
