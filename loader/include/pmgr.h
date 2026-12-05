#pragma once

#include <stdint.h>

bool pmgr_ps_enable(uint32_t ps_id);
bool pmgr_clk_enable(uint32_t clk_id);
bool pmgr_clk_ensure_enabled(uint32_t clk_id);
bool pmgr_clk_set_div(uint32_t clk_id, uint32_t div);
void pmgr_ps_reset(uint32_t ps_id, uint32_t pulse_us);
uint32_t pmgr_get_pll3_freq(void);
