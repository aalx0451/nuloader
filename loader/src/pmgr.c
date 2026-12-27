#include <hw_regs.h>
#include <i2c.h>
#include <mmio.h>
#include <pmgr.h>
#include <timer.h>

#include <stdcountof.h>
#include <stddef.h>

constexpr uint32_t PMGR_TIMEOUT_US = 50'000u;

[[gnu::always_inline]] static inline uintptr_t pmgr_ps_addr(uint32_t ps_id)
{
    return PMGR_BASE + PMGR_PS_OFFSET + (uintptr_t)ps_id * 4u;
}

[[gnu::always_inline]] static inline uintptr_t pmgr_clk_addr(uint32_t clk_id)
{
    return PMGR_BASE + PMGR_CLK_OFFSET + (uintptr_t)clk_id * 4u;
}

[[gnu::always_inline]] static inline uint32_t pmgr_rd(uint32_t off)
{
    return mmio_read32(PMGR_BASE + off);
}
[[gnu::always_inline]] static inline void pmgr_wr(uint32_t off, uint32_t val)
{
    mmio_write32(PMGR_BASE + off, val);
}

static bool pmgr_wait_mask(uintptr_t addr, uint32_t mask, uint32_t want)
{
    for (auto t = timer_timeout_start_us(PMGR_TIMEOUT_US); !timer_timeout_expired(t);)
        if ((mmio_read32(addr) & mask) == want)
            return true;
    return false;
}

static bool pmgr_write_wait(uintptr_t addr, uint32_t val, uint32_t pending_mask)
{
    mmio_write32(addr, val);
    return pmgr_wait_mask(addr, pending_mask, 0u);
}

static bool pmgr_ensure_pll_locked(uint32_t ctl_off,
                                   uint32_t param_off,
                                   uint32_t p,
                                   uint32_t m,
                                   uint32_t s,
                                   uint32_t afc,
                                   bool is_cpu)
{
    uint32_t pms = ((p & 0x3fu) << 14) | ((m & 0x3ffu) << 3) | (s & 0x7u);
    uint32_t ctl = pmgr_rd(ctl_off);
    bool ready = (ctl & PMGR_PLL_ENABLE) && (ctl & PMGR_PLL_REAL_LOCK) &&
                 !(ctl & (PMGR_PLL_EXT_BYPASS | PMGR_PLL_BYPASS));

    if (ready && (ctl & ((0x3fu << 14) | (0x3ffu << 3) | 0x7u)) == pms)
        return true;

    if (is_cpu) {
        if (!pmgr_write_wait(PMGR_BASE + PMGR_CPU_CLK_CFG, 0x8000'8421u, PMGR_CLK_PENDING))
            return false;
    } else if (ready) {
        return true;
    }

    pmgr_wr(param_off, ((afc & 0x3fu) << 17) | 2400u);
    pmgr_wr(ctl_off, PMGR_PLL_ENABLE | PMGR_PLL_LOAD | pms);
    return pmgr_wait_mask(PMGR_BASE + ctl_off, PMGR_PLL_REAL_LOCK, PMGR_PLL_REAL_LOCK);
}

bool pmgr_ps_enable(uint32_t ps_id)
{
    auto addr = pmgr_ps_addr(ps_id);
    mmio_write32(addr, (mmio_read32(addr) & ~PMGR_PS_CLEAR_MASK) | PMGR_PS_ACTIVE);
    for (auto t = timer_timeout_start_us(PMGR_TIMEOUT_US); !timer_timeout_expired(t);) {
        auto s = mmio_read32(addr);
        if (((s ^ (s >> PMGR_PS_ACTUAL_SHIFT)) & PMGR_PS_TARGET_MASK) == 0u)
            return true;
    }
    return false;
}

bool pmgr_clk_enable(uint32_t clk_id)
{
    auto addr = pmgr_clk_addr(clk_id);
    return pmgr_write_wait(addr, mmio_read32(addr) | PMGR_CLK_ENABLE, PMGR_CLK_PENDING);
}

void pmgr_ps_reset(uint32_t ps_id, uint32_t pulse_us)
{
    auto addr = pmgr_ps_addr(ps_id);
    auto val = mmio_read32(addr) & ~PMGR_PS_RESET;
    mmio_write32(addr, val | PMGR_PS_RESET);
    timer_delay_us(pulse_us);
    mmio_write32(addr, val);
}

bool pmgr_clk_ensure_enabled(uint32_t clk_id)
{
    auto addr = pmgr_clk_addr(clk_id);
    auto val = mmio_read32(addr);
    if ((val & PMGR_CLK_DIV_MASK) == 0u)
        val |= 1u;
    return pmgr_write_wait(addr, val | PMGR_CLK_ENABLE, PMGR_CLK_PENDING);
}

bool pmgr_clk_set_div(uint32_t clk_id, uint32_t div)
{
    auto addr = pmgr_clk_addr(clk_id);
    uint32_t clamped = div & PMGR_CLK_DIV_MASK;
    if (clamped == 0u)
        clamped = 1u;
    return pmgr_write_wait(addr,
                           (mmio_read32(addr) & ~PMGR_CLK_DIV_MASK) | clamped | PMGR_CLK_ENABLE,
                           PMGR_CLK_PENDING);
}

uint32_t pmgr_get_pll3_freq()
{
    auto reg = pmgr_rd(PMGR_PLL3_OFFSET);
    if ((reg & PMGR_PLL_ENABLE) == 0u)
        return 0u;
    if ((reg & PMGR_PLL_BYPASS_MASK) != 0u)
        return PMGR_PLL_BYPASS_HZ;

    uint32_t m = (reg >> 3) & 0x3ffu, p = (reg >> 14) & 0x3fu, s = reg & 0x7u;
    if (p == 0u)
        return 0u;
    uint64_t freq = (((uint64_t)m * PMGR_PLL_REF_HZ) / p) >> s;
    return (freq > 0xffff'ffffull) ? 0u : (uint32_t)freq;
}

uint32_t pmgr_measure_cpu_mhz()
{
    // Rough estimate assuming ~11 cycles per loop iteration on Cortex-A9.
    uint32_t cnt = 100'000u, acc = 0u;
    uint64_t t0 = timer_ticks();
    __asm__ volatile("1:\n"
                     "add %1, %1, #1\n"
                     "add %1, %1, #1\n"
                     "add %1, %1, #1\n"
                     "add %1, %1, #1\n"
                     "add %1, %1, #1\n"
                     "add %1, %1, #1\n"
                     "add %1, %1, #1\n"
                     "add %1, %1, #1\n"
                     "add %1, %1, #1\n"
                     "add %1, %1, #1\n"
                     "subs %0, %0, #1\n"
                     "bne 1b\n"
                     : "+r"(cnt), "+r"(acc)
                     :
                     : "cc");
    uint64_t dt = timer_ticks() - t0;
    return dt ? (uint32_t)((1'100'000ull * TIMER_TICKS_PER_US) / dt) : 0u;
}

static void pmgr_write_perf_slot(uint32_t slot, const uint32_t vals[3])
{
    uint32_t off = PMGR_PERF_STATE_BASE + slot * 0x10u;
    pmgr_wr(off + 0x0u, vals[0]);
    pmgr_wr(off + 0x4u, vals[1]);
    pmgr_wr(off + 0x8u, vals[2]);
}

void pmgr_prepare_for_xnu(pmgr_xnu_info_t *info)
{
    uint8_t buck0 = 0u, buck2 = 0u;
    bool has_b0 = i2c0_read_reg8(PMU_I2C_ADDR, PMU_REG_BUCK0, &buck0);
    bool has_b2 = i2c0_read_reg8(PMU_I2C_ADDR, PMU_REG_BUCK2, &buck2);

    if (info != nullptr) {
        info->pre_cpu_cfg = pmgr_rd(PMGR_CPU_CLK_CFG);
        info->pre_perf_ctl = pmgr_rd(PMGR_PERF_STATE_CTL);
        info->pre_pll0 = pmgr_rd(PMGR_PLL0_CTL);
        info->pre_pll2 = pmgr_rd(PMGR_PLL2_CTL);
        info->pre_cpu1_ps = mmio_read32(pmgr_ps_addr(PMGR_PS_CPU1));
        info->pre_buck0 = buck0;
        info->pre_buck2 = buck2;
    }

    bool raised = false;
    if (has_b0 && buck0 < 0xb8u && i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BUCK0, 0xb8u)) {
        buck0 = 0xb8u;
        raised = true;
    }
    if (has_b2 && buck2 < 0xb0u && i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BUCK2, 0xb0u)) {
        buck2 = 0xb0u;
        raised = true;
    }
    if (raised)
        timer_delay_us(250u);

    pmgr_write_wait(PMGR_BASE + PMGR_EMA_CTL_CPU, 1u, PMGR_EMA_CTL_SPIN);
    pmgr_write_wait(PMGR_BASE + PMGR_EMA_CTL_SOC, 0x1fu, PMGR_EMA_CTL_SPIN);

    bool voltage_ok = has_b0 && buck0 >= 0xb8u && has_b2 && buck2 >= 0xb0u;
    bool pll0_ok = voltage_ok &&
                   pmgr_ensure_pll_locked(PMGR_PLL0_CTL, PMGR_PLL0_PARAM, 6u, 250u, 1u, 13u, true);
    (void)pmgr_ensure_pll_locked(PMGR_PLL2_CTL, PMGR_PLL2_PARAM, 6u, 200u, 2u, 28u, false);
    (void)pmgr_ensure_pll_locked(PMGR_PLL3_OFFSET, PMGR_PLL3_PARAM, 4u, 171u, 1u, 28u, false);

    pmgr_wr(PMGR_PLL_GATES, pmgr_rd(PMGR_PLL_GATES) | (1u << 3));

    static constexpr uint32_t K94_PERF_STATES[5][3] = {
        {0x0122'0001u, 0x0021'0122u, 0x0000'0021u}, // high
        {0x0243'0002u, 0x0121'0224u, 0x0000'0022u}, // med
        {0x0443'0002u, 0x0221'0424u, 0x0000'0022u}, // low
        {0x1f43'0002u, 0x0321'0824u, 0x0000'0022u}, // p-state
        {0x0443'0002u, 0x0021'0124u, 0x0000'0022u}, // memcal
    };

    uint32_t cur_ps = pmgr_rd(PMGR_PERF_STATE_CTL) & 0xfu;
    for (size_t i = 0u; i < countof(K94_PERF_STATES); i++)
        if (2u + i != cur_ps)
            pmgr_write_perf_slot(2u + i, K94_PERF_STATES[i]);

    if (pmgr_rd(PMGR_PLL2_CTL) & PMGR_PLL_REAL_LOCK) {
        pmgr_write_wait(PMGR_BASE + PMGR_PERF_STATE_CTL, 2u, PMGR_PERF_STATE_PENDING);
        if (cur_ps == 2u) {
            uint32_t off2 = PMGR_PERF_STATE_BASE + 2u * 0x10u;
            if (pmgr_rd(off2) != K94_PERF_STATES[0][0] ||
                pmgr_rd(off2 + 4u) != K94_PERF_STATES[0][1] ||
                pmgr_rd(off2 + 8u) != K94_PERF_STATES[0][2]) {
                if (pmgr_write_wait(PMGR_BASE + PMGR_PERF_STATE_CTL, 3u, PMGR_PERF_STATE_PENDING)) {
                    pmgr_write_perf_slot(2u, K94_PERF_STATES[0]);
                    (void)pmgr_write_wait(
                        PMGR_BASE + PMGR_PERF_STATE_CTL, 2u, PMGR_PERF_STATE_PENDING);
                }
            }
        }
    }

    if (pmgr_rd(PMGR_SCRATCH1) == 0u)
        pmgr_wr(PMGR_SCRATCH1, 0x5432'5032u);

    if (pll0_ok && (pmgr_rd(PMGR_PLL0_CTL) & PMGR_PLL_REAL_LOCK))
        (void)pmgr_write_wait(PMGR_BASE + PMGR_CPU_CLK_CFG, 0x9001'1041u, PMGR_CLK_PENDING);

    if (pmgr_rd(PMGR_PLL3_OFFSET) & PMGR_PLL_REAL_LOCK) {
        static constexpr struct {
            uint32_t off;
            uint32_t val;
        } BUS_CLKS[] = {
            {PMGR_PCLK1_CLK_CFG, 0xA000'0006u},
            {PMGR_PREDIV0_CLK_CFG, 0xA000'0005u},
            {PMGR_PREDIV1_CLK_CFG, 0xA000'0002u},
            {PMGR_PREDIV2_CLK_CFG, 0xA000'0003u},
            {PMGR_HPERFRT_CLK_CFG, 0x8000'0001u},
            {PMGR_HPERFNRT_CLK_CFG, 0x8000'0001u},
            {PMGR_IOP_CLK_CFG, 0xB000'0001u},
            {PMGR_CDIO_CLK_CFG, 0xB000'0001u},
            {PMGR_LPERFS_CLK_CFG, 0xB000'0002u},
            {PMGR_PCLK0_CLK_CFG, 0x8000'0001u},
            {PMGR_PCLK2_CLK_CFG, 0x8000'0001u},
            {PMGR_PCLK3_CLK_CFG, 0x8000'0001u},
        };
        for (size_t i = 0u; i < countof(BUS_CLKS); i++)
            pmgr_write_wait(PMGR_BASE + BUS_CLKS[i].off, BUS_CLKS[i].val, PMGR_CLK_PENDING);
    }

    static constexpr struct {
        uint32_t id;
        uint32_t a;
        uint32_t b;
    } PG_TIMES[] = {
        {1u, 208u << 16, 32u << 26},
        {2u, 208u << 16, 32u << 26},
        {3u, 54u << 16, 0u},
        {4u, 36u << 16, 0u},
        {5u, 36u << 16, 0u},
        {6u, (192u << 16) | 2u, (32u << 26) | (2u << 16) | (2u << 8) | 4u},
        {7u, (568u << 16) | 7u, (2u << 16) | (2u << 8) | 4u},
        {8u, (621u << 16) | 6u, (2u << 16) | (2u << 8) | 9u},
        {9u, (605u << 16) | 9u, (2u << 16) | (2u << 8) | 4u},
        {10u, (366u << 16) | 4u, (2u << 16) | (2u << 8) | 4u},
        {11u, (472u << 16) | 6u, (2u << 16) | (2u << 8) | 4u},
        {12u, (529u << 16) | 8u, (2u << 16) | (2u << 8) | 4u},
        {13u, (275u << 16) | 4u, (2u << 16) | (2u << 8) | 4u},
        {14u, (149u << 16) | 1u, (2u << 16) | (2u << 8) | 4u},
    };
    for (size_t i = 0u; i < countof(PG_TIMES); i++) {
        uint32_t off = PMGR_PWR_GATE_TIME_BASE + PG_TIMES[i].id * 8u;
        pmgr_wr(off, PG_TIMES[i].a);
        if (PG_TIMES[i].b != 0u)
            pmgr_wr(off + 4u, PG_TIMES[i].b);
    }

    pmgr_ps_enable(PMGR_PS_SCU);
    pmgr_ps_enable(PMGR_PS_L2RAM0);
    pmgr_ps_enable(PMGR_PS_L2RAM1);
    pmgr_ps_enable(PMGR_PS_CPU_REGS);

    pmgr_wr(PMGR_CPU_CFG, pmgr_rd(PMGR_CPU_CFG) | (1u << 31));
    pmgr_ps_reset(PMGR_PS_CPU1, 5u);
    pmgr_wr(PMGR_CORE_OFFLINE_SET, 2u);

    if (info != nullptr) {
        info->post_cpu_cfg = pmgr_rd(PMGR_CPU_CLK_CFG);
        info->post_perf_ctl = pmgr_rd(PMGR_PERF_STATE_CTL);
        info->post_pll0 = pmgr_rd(PMGR_PLL0_CTL);
        info->post_pll2 = pmgr_rd(PMGR_PLL2_CTL);
        info->post_cpu1_ps = mmio_read32(pmgr_ps_addr(PMGR_PS_CPU1));
        info->post_scratch1 = pmgr_rd(PMGR_SCRATCH1);
        info->post_buck0 = buck0;
        info->post_buck2 = buck2;
        info->cpu_mhz = pmgr_measure_cpu_mhz();
    }
}
