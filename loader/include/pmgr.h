#pragma once

#include <stdint.h>

bool pmgr_ps_enable(uint32_t ps_id);
bool pmgr_clk_enable(uint32_t clk_id);
void pmgr_ps_reset(uint32_t ps_id, uint32_t pulse_us);
