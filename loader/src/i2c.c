#include <gpio.h>
#include <hw_regs.h>
#include <i2c.h>
#include <mmio.h>
#include <pmgr.h>
#include <timer.h>

#include <stddef.h>
#include <stddefer.h>

constexpr uint32_t I2C_TIMEOUT_US = 50'000u;

static bool i2c0_wait_done(void)
{
    auto st = 0u;
    auto timeout = timer_timeout_start_us(I2C_TIMEOUT_US);
    bool signaled = false;

    while (!timer_timeout_expired(timeout)) {
        st = mmio_read32(I2C0_BASE + I2C_REG_STAT);
        if ((st & I2C_STAT_WAIT_MASK) != 0u) {
            signaled = true;
            break;
        }
    }

    if (!signaled) {
        return false;
    }

    mmio_write32(I2C0_BASE + I2C_REG_STAT, st);
    if ((st & I2C_STAT_ERR_MASK) != 0u) {
        return false;
    }
    return (st & I2C_STAT_DONE) != 0u;
}

static void i2c0_wait_idle(void)
{
    auto timeout = timer_timeout_start_us(I2C_TIMEOUT_US);
    while (!timer_timeout_expired(timeout)) {
        if ((mmio_read32(I2C0_BASE + I2C_REG_STAT) & I2C_STAT_BUSY) == 0u) {
            break;
        }
    }
    mmio_write32(I2C0_BASE + I2C_REG_STAT, I2C_STAT_DONE);
}

void i2c0_init(void)
{
    pmgr_ps_enable(PMGR_PS_I2C0);
    pmgr_clk_enable(PMGR_CLK_I2C0_A);
    pmgr_clk_enable(PMGR_CLK_I2C0_B);
    pmgr_ps_reset(PMGR_PS_I2C0, 10u);

    gpio_cfg_alt0(GPIO_PIN_I2C0_SDA);
    gpio_cfg_alt0(GPIO_PIN_I2C0_SCL);

    mmio_write32(I2C0_BASE + I2C_REG_CLKCON, I2C_CLKCON_DEFAULT);
    mmio_write32(I2C0_BASE + I2C_REG_STAT, I2C_STAT_INIT_CLEAR);
    mmio_write32(I2C0_BASE + I2C_REG_CTL, I2C_CTL_ENABLE);
}

bool i2c0_write_reg8(uint8_t addr7, uint8_t reg, uint8_t val)
{
    defer i2c0_wait_idle();

    mmio_write32(I2C0_BASE + I2C_REG_CTL, 0u);
    mmio_write32(I2C0_BASE + I2C_REG_TX, I2C_TX_START | ((uint32_t)addr7 << 1));
    mmio_write32(I2C0_BASE + I2C_REG_TX, reg);
    mmio_write32(I2C0_BASE + I2C_REG_TX, I2C_TX_STOP | val);
    mmio_write32(I2C0_BASE + I2C_REG_CTL, I2C_CTL_ENABLE);

    return i2c0_wait_done();
}

bool i2c0_read_reg8(uint8_t addr7, uint8_t reg, uint8_t *out)
{
    if (out == nullptr) {
        return false;
    }

    defer i2c0_wait_idle();

    mmio_write32(I2C0_BASE + I2C_REG_CTL, 0u);
    mmio_write32(I2C0_BASE + I2C_REG_TX, I2C_TX_START | ((uint32_t)addr7 << 1));
    mmio_write32(I2C0_BASE + I2C_REG_TX, reg);
    mmio_write32(I2C0_BASE + I2C_REG_TX, I2C_TX_START | ((uint32_t)addr7 << 1) | I2C_ADDR_RD_BIT);
    mmio_write32(I2C0_BASE + I2C_REG_TX, I2C_TX_STOP | I2C_TX_READ | 1u);
    mmio_write32(I2C0_BASE + I2C_REG_CTL, I2C_CTL_ENABLE);

    if (!i2c0_wait_done()) {
        return false;
    }

    auto timeout = timer_timeout_start_us(I2C_TIMEOUT_US);
    while (!timer_timeout_expired(timeout)) {
        auto rx = mmio_read32(I2C0_BASE + I2C_REG_RX);
        if ((rx & I2C_RX_EMPTY) == 0u) {
            *out = (uint8_t)(rx & I2C_RX_DATA_MASK);
            return true;
        }
    }

    return false;
}
