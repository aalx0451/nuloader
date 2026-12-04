#pragma once

#include <stdint.h>

constexpr uint16_t PMU_BL_LEVEL_MAX = 0x07ffu;

void pmu_backlight_set(bool on, uint16_t level);
