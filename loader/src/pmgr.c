#include <hw_regs.h>
#include <i2c.h>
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

static bool pmgr_write_clk_reg(uint32_t reg_off, uint32_t val)
{
    uintptr_t addr = PMGR_BASE + reg_off;
    mmio_write32(addr, val);
    auto timeout = timer_timeout_start_us(PMGR_TIMEOUT_US);
    while (!timer_timeout_expired(timeout)) {
        if ((mmio_read32(addr) & PMGR_CLK_PENDING) == 0u) {
            return true;
        }
    }
    return false;
}

static bool pmgr_set_perf_state(uint32_t state_idx)
{
    uintptr_t addr = PMGR_BASE + PMGR_PERF_STATE_CTL;
    mmio_write32(addr, state_idx & 0xfu);
    auto timeout = timer_timeout_start_us(PMGR_TIMEOUT_US);
    while (!timer_timeout_expired(timeout)) {
        if ((mmio_read32(addr) & PMGR_PERF_STATE_PENDING) == 0u) {
            return true;
        }
    }
    return false;
}

static void pmgr_ensure_pll_locked(uint32_t ctl_off,
                                   uint32_t param_off,
                                   uint32_t p,
                                   uint32_t m,
                                   uint32_t s,
                                   uint32_t afc,
                                   bool is_cpu)
{
    uint32_t pms = ((p & 0x3fu) << 14) | ((m & 0x3ffu) << 3) | (s & 0x7u);
    uint32_t ctl = mmio_read32(PMGR_BASE + ctl_off);

    bool enabled = (ctl & PMGR_PLL_ENABLE) != 0u;
    bool locked = (ctl & PMGR_PLL_REAL_LOCK) != 0u;
    bool bypassed = (ctl & (PMGR_PLL_EXT_BYPASS | PMGR_PLL_BYPASS)) != 0u;
    bool match_pms = (ctl & ((0x3fu << 14) | (0x3ffu << 3) | 0x7u)) == pms;

    if (enabled && locked && !bypassed && match_pms) {
        return;
    }

    if (is_cpu) {
        (void)pmgr_write_clk_reg(PMGR_CPU_CLK_CFG, 0x8000'8421u);
    } else if (enabled && locked && !bypassed) {
        return;
    }

    mmio_write32(PMGR_BASE + param_off, ((afc & 0x3fu) << 17) | 2400u);
    mmio_write32(PMGR_BASE + ctl_off, PMGR_PLL_ENABLE | PMGR_PLL_LOAD | pms);

    auto timeout = timer_timeout_start_us(PMGR_TIMEOUT_US);
    while (!timer_timeout_expired(timeout)) {
        if ((mmio_read32(PMGR_BASE + ctl_off) & PMGR_PLL_REAL_LOCK) != 0u) {
            break;
        }
    }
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
    auto val = mmio_read32(addr) & ~PMGR_PS_RESET;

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

uint32_t pmgr_measure_cpu_mhz(void)
{
    constexpr uint32_t ITERS = 100'000u;
    uint32_t cnt = ITERS;
    uint32_t acc = 0u;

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
    if (dt == 0ull) {
        return 0u;
    }
    return (uint32_t)((1'100'000ull * TIMER_TICKS_PER_US) / dt);
}

void pmgr_prepare_for_xnu(pmgr_xnu_info_t *info)
{
    uint8_t buck0 = 0u;
    uint8_t buck2 = 0u;
    bool has_b0 = i2c0_read_reg8(PMU_I2C_ADDR, PMU_REG_BUCK0, &buck0);
    bool has_b2 = i2c0_read_reg8(PMU_I2C_ADDR, PMU_REG_BUCK2, &buck2);

    if (info != nullptr) {
        info->pre_cpu_cfg = mmio_read32(PMGR_BASE + PMGR_CPU_CLK_CFG);
        info->pre_perf_ctl = mmio_read32(PMGR_BASE + PMGR_PERF_STATE_CTL);
        info->pre_pll0 = mmio_read32(PMGR_BASE + PMGR_PLL0_CTL);
        info->pre_pll2 = mmio_read32(PMGR_BASE + PMGR_PLL2_CTL);
        info->pre_cpu1_ps = mmio_read32(pmgr_ps_addr(PMGR_PS_CPU1));
        info->pre_buck0 = buck0;
        info->pre_buck2 = buck2;
    }

    bool raised_voltage = false;
    if (has_b0 && buck0 < 0xb8u) {
        if (i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BUCK0, 0xb8u)) {
            buck0 = 0xb8u;
            raised_voltage = true;
        }
    }
    if (has_b2 && buck2 < 0xb0u) {
        if (i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BUCK2, 0xb0u)) {
            buck2 = 0xb0u;
            raised_voltage = true;
        }
    }
    if (raised_voltage) {
        timer_delay_us(250u);
    }

    mmio_write32(PMGR_BASE + PMGR_EMA_CTL_CPU, 1u);
    for (auto t = timer_timeout_start_us(PMGR_TIMEOUT_US); !timer_timeout_expired(t);) {
        if ((mmio_read32(PMGR_BASE + PMGR_EMA_CTL_CPU) & PMGR_EMA_CTL_SPIN) == 0u) {
            break;
        }
    }
    mmio_write32(PMGR_BASE + PMGR_EMA_CTL_SOC, 0x1fu);
    for (auto t = timer_timeout_start_us(PMGR_TIMEOUT_US); !timer_timeout_expired(t);) {
        if ((mmio_read32(PMGR_BASE + PMGR_EMA_CTL_SOC) & PMGR_EMA_CTL_SPIN) == 0u) {
            break;
        }
    }

    pmgr_ensure_pll_locked(PMGR_PLL0_CTL, PMGR_PLL0_PARAM, 6u, 250u, 1u, 13u, true);
    pmgr_ensure_pll_locked(PMGR_PLL2_CTL, PMGR_PLL2_PARAM, 6u, 200u, 2u, 28u, false);
    pmgr_ensure_pll_locked(PMGR_PLL3_OFFSET, PMGR_PLL3_PARAM, 4u, 171u, 1u, 28u, false);

    uint32_t gates = mmio_read32(PMGR_BASE + PMGR_PLL_GATES);
    mmio_write32(PMGR_BASE + PMGR_PLL_GATES, gates | (1u << 3));

    static constexpr uint32_t K94_PERF_STATES[5][3] = {
        {0x0122'0001u, 0x0021'0122u, 0x0000'0021u}, // high
        {0x0243'0002u, 0x0121'0224u, 0x0000'0022u}, // med
        {0x0443'0002u, 0x0221'0424u, 0x0000'0022u}, // low
        {0x1f43'0002u, 0x0321'0824u, 0x0000'0022u}, // p-state
        {0x0443'0002u, 0x0021'0124u, 0x0000'0022u}, // memcal
    };

    uint32_t cur_ps = mmio_read32(PMGR_BASE + PMGR_PERF_STATE_CTL) & 0xfu;
    for (uint32_t i = 0u; i < 5u; i++) {
        uint32_t slot = 2u + i;
        if (slot == cur_ps) {
            continue;
        }
        uintptr_t base = PMGR_BASE + PMGR_PERF_STATE_BASE + (uintptr_t)slot * 0x10u;
        mmio_write32(base + 0x0u, K94_PERF_STATES[i][0]);
        mmio_write32(base + 0x4u, K94_PERF_STATES[i][1]);
        mmio_write32(base + 0x8u, K94_PERF_STATES[i][2]);
    }
    if ((mmio_read32(PMGR_BASE + PMGR_PLL2_CTL) & PMGR_PLL_REAL_LOCK) != 0u) {
        (void)pmgr_set_perf_state(2u);
        if (cur_ps == 2u) {
            uintptr_t base2 = PMGR_BASE + PMGR_PERF_STATE_BASE + 2u * 0x10u;
            if (mmio_read32(base2) != K94_PERF_STATES[0][0] ||
                mmio_read32(base2 + 0x4u) != K94_PERF_STATES[0][1]) {
                (void)pmgr_set_perf_state(3u);
                mmio_write32(base2 + 0x0u, K94_PERF_STATES[0][0]);
                mmio_write32(base2 + 0x4u, K94_PERF_STATES[0][1]);
                mmio_write32(base2 + 0x8u, K94_PERF_STATES[0][2]);
                (void)pmgr_set_perf_state(2u);
            }
        }
    }

    if (mmio_read32(PMGR_BASE + PMGR_SCRATCH1) == 0u) {
        mmio_write32(PMGR_BASE + PMGR_SCRATCH1, 0x5432'5032u);
    }

    if ((mmio_read32(PMGR_BASE + PMGR_PLL0_CTL) & PMGR_PLL_REAL_LOCK) != 0u) {
        (void)pmgr_write_clk_reg(PMGR_CPU_CLK_CFG, 0x9001'1041u);
    }

    if ((mmio_read32(PMGR_BASE + PMGR_PLL3_OFFSET) & PMGR_PLL_REAL_LOCK) != 0u) {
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
        for (uint32_t i = 0u; i < (uint32_t)(sizeof(BUS_CLKS) / sizeof(BUS_CLKS[0])); i++) {
            (void)pmgr_write_clk_reg(BUS_CLKS[i].off, BUS_CLKS[i].val);
        }
    }

    static constexpr struct {
        uint32_t id;
        uint32_t a;
        uint32_t b;
        bool has_b;
    } PG_TIMES[] = {
        {1u, 208u << 16, 32u << 26, true},
        {2u, 208u << 16, 32u << 26, true},
        {3u, 54u << 16, 0u, false},
        {4u, 36u << 16, 0u, false},
        {5u, 36u << 16, 0u, false},
        {6u, (192u << 16) | 2u, (32u << 26) | (2u << 16) | (2u << 8) | 4u, true},
        {7u, (568u << 16) | 7u, (2u << 16) | (2u << 8) | 4u, true},
        {8u, (621u << 16) | 6u, (2u << 16) | (2u << 8) | 9u, true},
        {9u, (605u << 16) | 9u, (2u << 16) | (2u << 8) | 4u, true},
        {10u, (366u << 16) | 4u, (2u << 16) | (2u << 8) | 4u, true},
        {11u, (472u << 16) | 6u, (2u << 16) | (2u << 8) | 4u, true},
        {12u, (529u << 16) | 8u, (2u << 16) | (2u << 8) | 4u, true},
        {13u, (275u << 16) | 4u, (2u << 16) | (2u << 8) | 4u, true},
        {14u, (149u << 16) | 1u, (2u << 16) | (2u << 8) | 4u, true},
    };
    for (uint32_t i = 0u; i < (uint32_t)(sizeof(PG_TIMES) / sizeof(PG_TIMES[0])); i++) {
        uintptr_t base = PMGR_BASE + PMGR_PWR_GATE_TIME_BASE + (uintptr_t)PG_TIMES[i].id * 8u;
        mmio_write32(base + 0u, PG_TIMES[i].a);
        if (PG_TIMES[i].has_b) {
            mmio_write32(base + 4u, PG_TIMES[i].b);
        }
    }

    (void)pmgr_ps_enable(PMGR_PS_SCU);
    (void)pmgr_ps_enable(PMGR_PS_L2RAM0);
    (void)pmgr_ps_enable(PMGR_PS_L2RAM1);
    (void)pmgr_ps_enable(PMGR_PS_CPU_REGS);

    mmio_write32(PMGR_BASE + PMGR_CPU_CFG, mmio_read32(PMGR_BASE + PMGR_CPU_CFG) | (1u << 31));

    pmgr_ps_reset(PMGR_PS_CPU1, 5u);
    mmio_write32(PMGR_BASE + PMGR_CORE_OFFLINE_SET, 2u);

    if (info != nullptr) {
        info->post_cpu_cfg = mmio_read32(PMGR_BASE + PMGR_CPU_CLK_CFG);
        info->post_perf_ctl = mmio_read32(PMGR_BASE + PMGR_PERF_STATE_CTL);
        info->post_pll0 = mmio_read32(PMGR_BASE + PMGR_PLL0_CTL);
        info->post_pll2 = mmio_read32(PMGR_BASE + PMGR_PLL2_CTL);
        info->post_cpu1_ps = mmio_read32(pmgr_ps_addr(PMGR_PS_CPU1));
        info->post_scratch1 = mmio_read32(PMGR_BASE + PMGR_SCRATCH1);
        info->post_buck0 = buck0;
        info->post_buck2 = buck2;
        info->cpu_mhz = pmgr_measure_cpu_mhz();
    }
}
