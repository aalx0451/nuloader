#include <hw_regs.h>
#include <mmio.h>
#include <timer.h>

uint64_t timer_ticks()
{
    uint32_t hi1 = 0u, lo = 0u;
    for (uint32_t i = 0u; i < 64u; i++) {
        hi1 = mmio_read32(TIMER_BASE + TIMER_REG_HI);
        lo = mmio_read32(TIMER_BASE + TIMER_REG_LO);
        auto hi2 = mmio_read32(TIMER_BASE + TIMER_REG_HI);
        if (hi1 == hi2)
            return ((uint64_t)hi1 << 32) | lo;
    }
    return ((uint64_t)hi1 << 32) | lo;
}

timer_timeout_t timer_timeout_start_us(uint32_t us)
{
    return (timer_timeout_t){
        .start_ticks = timer_ticks(),
        .delta_ticks = (uint64_t)us * TIMER_TICKS_PER_US,
    };
}

bool timer_timeout_expired(timer_timeout_t timeout)
{
    return (timer_ticks() - timeout.start_ticks) >= timeout.delta_ticks;
}

void timer_delay_us(uint32_t us)
{
    auto timeout = timer_timeout_start_us(us);
    while (!timer_timeout_expired(timeout)) {
        __asm__ volatile("nop");
    }
}
