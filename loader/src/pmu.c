#include <hw_regs.h>
#include <i2c.h>
#include <pmu.h>

bool pmu_backlight_set(bool on, uint16_t level)
{
    if (!i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BANK, 0x00u))
        return false;

    if (on) {
        if (level > PMU_BL_LEVEL_MAX) {
            level = PMU_BL_LEVEL_MAX;
        }

        if (!i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_MSB, (uint8_t)((level >> 3) & 0xffu)) ||
            !i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_LSB, (uint8_t)(level & 0x07u))) {
            return false;
        }

        uint8_t cfg = 0u;
        uint8_t new_cfg =
            i2c0_read_reg8(PMU_I2C_ADDR, PMU_REG_BL_CFG, &cfg) ? (uint8_t)((cfg & 0xcbu) | 0x18u)
                                                               : 0x18u;
        if (!i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_CFG, new_cfg))
            return false;

        return i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_EN, 0x3fu);
    } else {
        bool ok = i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_EN, 0x00u);
        ok &= i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_MSB, 0x00u);
        ok &= i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_LSB, 0x00u);

        uint8_t cfg = 0u;
        if (i2c0_read_reg8(PMU_I2C_ADDR, PMU_REG_BL_CFG, &cfg)) {
            ok &= i2c0_write_reg8(PMU_I2C_ADDR, PMU_REG_BL_CFG, (uint8_t)(cfg & 0xf7u));
        }
        return ok;
    }
}
