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
