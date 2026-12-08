#pragma once

#include <stdint.h>

typedef struct {
    uint32_t pre_cpu_cfg;
    uint32_t pre_perf_ctl;
    uint32_t pre_pll0;
    uint32_t pre_pll2;
    uint32_t pre_cpu1_ps;
    uint32_t post_cpu_cfg;
    uint32_t post_perf_ctl;
    uint32_t post_pll0;
    uint32_t post_pll2;
    uint32_t post_cpu1_ps;
    uint32_t post_scratch1;
    uint32_t cpu_mhz;
    uint8_t pre_buck0;
    uint8_t pre_buck2;
    uint8_t post_buck0;
    uint8_t post_buck2;
} pmgr_xnu_info_t;

bool pmgr_ps_enable(uint32_t ps_id);
bool pmgr_clk_enable(uint32_t clk_id);
bool pmgr_clk_ensure_enabled(uint32_t clk_id);
bool pmgr_clk_set_div(uint32_t clk_id, uint32_t div);
void pmgr_ps_reset(uint32_t ps_id, uint32_t pulse_us);
uint32_t pmgr_get_pll3_freq(void);
uint32_t pmgr_measure_cpu_mhz(void);
void pmgr_prepare_for_xnu(pmgr_xnu_info_t *info);
