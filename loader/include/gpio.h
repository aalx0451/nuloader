#pragma once

#include <stdint.h>

void gpio_cfg_input(uint32_t pin);
void gpio_cfg_alt0(uint32_t pin);
void gpio_write(uint32_t pin, bool high);
bool gpio_read_active_low(uint32_t pin);
