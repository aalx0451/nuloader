#pragma once

#include <stdint.h>

void i2c0_init(void);
bool i2c0_write_reg8(uint8_t addr7, uint8_t reg, uint8_t val);
bool i2c0_read_reg8(uint8_t addr7, uint8_t reg, uint8_t *out);
