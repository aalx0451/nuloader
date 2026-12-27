#include <hw_regs.h>
#include <i2c.h>
#include <pmu.h>

void pmu_backlight_set(bool on, uint16_t level)
{
    if (!i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BANK, 0x00u))
        return;

    if (on) {
        if (level > PMU_BL_LEVEL_MAX) {
            level = PMU_BL_LEVEL_MAX;
        }

        i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_MSB, (uint8_t)((level >> 3) & 0xffu));
        i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_LSB, (uint8_t)(level & 0x07u));

        uint8_t cfg = 0u;
        if (i2c0_read_reg8(PMU_I2C_ADDR, PMU_REG_BL_CFG, &cfg)) {
            i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_CFG, (uint8_t)((cfg & 0xcbu) | 0x18u));
        } else {
            i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_CFG, 0x18u);
        }

        i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_EN, 0x3fu);
    } else {
        i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_EN, 0x00u);
        i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_MSB, 0x00u);
        i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_LSB, 0x00u);

        uint8_t cfg = 0u;
        if (i2c0_read_reg8(PMU_I2C_ADDR, PMU_REG_BL_CFG, &cfg)) {
            i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_CFG, (uint8_t)(cfg & 0xf7u));
        }
    }
}
