#pragma once

#include <stdint.h>

constexpr uint32_t EXEC_FLAG_DISABLE_CACHES = (1u << 0);
constexpr uint32_t EXEC_FLAG_PL310_OFF = (1u << 1);

typedef struct {
    uint32_t dst;
    uint32_t src;
    uint32_t len;
    uint32_t entry;
    uint32_t arg0;
    uint32_t arg1;
    uint32_t arg2;
    uint32_t flags;
} exec_params_t;

uintptr_t exec_self_start();
uintptr_t exec_self_end();
bool exec_in_dram(uint32_t addr, uint32_t size);
bool exec_ranges_overlap(uint32_t a_start, uint32_t a_size, uint32_t b_start, uint32_t b_size);
bool exec_pick_staging(uint32_t size, uint32_t dst_addr, uint32_t dst_size, uint32_t *out_addr);
bool exec_pick_trampoline(uint32_t avoid_a,
                          uint32_t avoid_a_size,
                          uint32_t avoid_b,
                          uint32_t avoid_b_size,
                          uint32_t *out_addr);
[[noreturn]] void exec_jump_relocated(const exec_params_t *params, uint32_t tramp_page);
