#include <gpio.h>
#include <hw_regs.h>
#include <i2c.h>
#include <mmio.h>
#include <pmgr.h>
#include <timer.h>

#include <stddefer.h>

constexpr uint32_t I2C_TIMEOUT_US = 50'000u;

[[gnu::always_inline]] static inline uint32_t i2c_rd(uint32_t reg)
{
    return mmio_read32(I2C0_BASE + reg);
}
[[gnu::always_inline]] static inline void i2c_wr(uint32_t reg, uint32_t val)
{
    mmio_write32(I2C0_BASE + reg, val);
}

static bool i2c0_wait_done()
{
    for (auto t = timer_timeout_start_us(I2C_TIMEOUT_US); !timer_timeout_expired(t);) {
        auto st = i2c_rd(I2C_REG_STAT);
        if ((st & I2C_STAT_WAIT_MASK) != 0u) {
            i2c_wr(I2C_REG_STAT, st);
            return !(st & I2C_STAT_ERR_MASK) && (st & I2C_STAT_DONE);
        }
    }
    return false;
}

static bool i2c0_wait_idle()
{
    bool idle = false;
    for (auto t = timer_timeout_start_us(I2C_TIMEOUT_US); !timer_timeout_expired(t);) {
        if ((i2c_rd(I2C_REG_STAT) & I2C_STAT_BUSY) == 0u) {
            idle = true;
            break;
        }
    }
    i2c_wr(I2C_REG_STAT, I2C_STAT_INIT_CLEAR);
    return idle;
}

static void i2c0_drain_rx()
{
    for (uint32_t i = 0u; i < 32u; i++) {
        if ((i2c_rd(I2C_REG_RX) & I2C_RX_EMPTY) != 0u)
            break;
    }
}

static bool i2c0_start_reg(uint8_t addr7, uint8_t reg)
{
    if (!i2c0_wait_idle()) {
        i2c_wr(I2C_REG_CTL, 0u);
        return false;
    }
    i2c_wr(I2C_REG_CTL, 0u);
    i2c_wr(I2C_REG_STAT, I2C_STAT_INIT_CLEAR);
    i2c0_drain_rx();
    i2c_wr(I2C_REG_TX, I2C_TX_START | (((uint32_t)addr7 & 0x7fu) << 1));
    i2c_wr(I2C_REG_TX, reg);
    return true;
}

void i2c0_init()
{
    pmgr_ps_enable(PMGR_PS_I2C0);
    pmgr_clk_enable(PMGR_CLK_I2C0_A);
    pmgr_clk_enable(PMGR_CLK_I2C0_B);
    pmgr_ps_reset(PMGR_PS_I2C0, 10u);

    gpio_cfg_alt0(GPIO_PIN_I2C0_SDA);
    gpio_cfg_alt0(GPIO_PIN_I2C0_SCL);

    i2c_wr(I2C_REG_CLKCON, I2C_CLKCON_DEFAULT);
    i2c_wr(I2C_REG_STAT, I2C_STAT_INIT_CLEAR);
    i2c_wr(I2C_REG_CTL, I2C_CTL_ENABLE);
}

bool i2c0_write_reg8(uint8_t addr7, uint8_t reg, uint8_t val)
{
    defer (void)i2c0_wait_idle();
    if (!i2c0_start_reg(addr7, reg))
        return false;
    i2c_wr(I2C_REG_TX, I2C_TX_STOP | val);
    i2c_wr(I2C_REG_CTL, I2C_CTL_ENABLE);
    if (!i2c0_wait_done()) {
        i2c_wr(I2C_REG_CTL, 0u);
        return false;
    }
    return true;
}

bool i2c0_read_reg8(uint8_t addr7, uint8_t reg, uint8_t *out)
{
    if (out == nullptr)
        return false;
    defer (void)i2c0_wait_idle();

    if (!i2c0_start_reg(addr7, reg))
        return false;
    i2c_wr(I2C_REG_TX, I2C_TX_START | (((uint32_t)addr7 & 0x7fu) << 1) | I2C_ADDR_RD_BIT);
    i2c_wr(I2C_REG_TX, I2C_TX_STOP | I2C_TX_READ | 1u);
    i2c_wr(I2C_REG_CTL, I2C_CTL_ENABLE);
    if (!i2c0_wait_done()) {
        i2c_wr(I2C_REG_CTL, 0u);
        return false;
    }

    for (auto t = timer_timeout_start_us(I2C_TIMEOUT_US); !timer_timeout_expired(t);) {
        auto rx = i2c_rd(I2C_REG_RX);
        if ((rx & I2C_RX_EMPTY) == 0u) {
            *out = (uint8_t)(rx & I2C_RX_DATA_MASK);
            return true;
        }
    }
    return false;
}
