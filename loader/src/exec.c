#include <exec.h>
#include <hw_regs.h>

constexpr uint32_t DRAM_BASE = 0x8000'0000u;
constexpr uint32_t DRAM_END = 0xa000'0000u;
constexpr uint32_t VRAM_SIZE = DISPLAY_STRIDE * DISPLAY_HEIGHT;
constexpr uint32_t TRAMP_PARAMS_OFF = 512u;

extern const uint8_t boot_trampoline[];
extern const uint8_t boot_trampoline_end[];
[[noreturn]] extern void exec_via_trampoline(uint32_t tramp_addr, const exec_params_t *params);

bool exec_in_dram(uint32_t addr, uint32_t size)
{
    if (size == 0u) {
        return false;
    }
    return addr >= DRAM_BASE && ((uint64_t)addr + size) <= (uint64_t)DRAM_END;
}

bool exec_ranges_overlap(uint32_t a_start, uint32_t a_size, uint32_t b_start, uint32_t b_size)
{
    if (a_size == 0u || b_size == 0u) {
        return false;
    }
    uint64_t a_end = (uint64_t)a_start + a_size;
    uint64_t b_end = (uint64_t)b_start + b_size;
    return ((uint64_t)a_start < b_end) && ((uint64_t)b_start < a_end);
}

static bool exec_addr_is_safe(uint32_t addr,
                              uint32_t size,
                              uint32_t avoid_a,
                              uint32_t avoid_a_size,
                              uint32_t avoid_b,
                              uint32_t avoid_b_size)
{
    if (!exec_in_dram(addr, size)) {
        return false;
    }
    uint32_t self_s = (uint32_t)exec_self_start();
    uint32_t self_sz = (uint32_t)(exec_self_end() - exec_self_start());
    if (exec_ranges_overlap(addr, size, self_s, self_sz)) {
        return false;
    }
    if (exec_ranges_overlap(addr, size, (uint32_t)VRAM_BASE, VRAM_SIZE)) {
        return false;
    }
    if (exec_ranges_overlap(addr, size, avoid_a, avoid_a_size)) {
        return false;
    }
    if (exec_ranges_overlap(addr, size, avoid_b, avoid_b_size)) {
        return false;
    }
    return true;
}

bool exec_pick_staging(uint32_t size, uint32_t dst_addr, uint32_t dst_size, uint32_t *out_addr)
{
    static constexpr uint32_t CANDIDATES[] = {
        0x8400'0000u,
        0x8800'0000u,
        0x8c00'0000u,
        0x9000'0000u,
        0x9400'0000u,
        0x8000'0000u,
    };

    if (exec_addr_is_safe(dst_addr, size, 0u, 0u, 0u, 0u)) {
        *out_addr = dst_addr;
        return true;
    }

    for (uint32_t i = 0u; i < (uint32_t)(sizeof(CANDIDATES) / sizeof(CANDIDATES[0])); i++) {
        if (exec_addr_is_safe(CANDIDATES[i], size, dst_addr, dst_size, 0u, 0u)) {
            *out_addr = CANDIDATES[i];
            return true;
        }
    }
    return false;
}

bool exec_pick_trampoline(uint32_t avoid_a,
                          uint32_t avoid_a_size,
                          uint32_t avoid_b,
                          uint32_t avoid_b_size,
                          uint32_t *out_addr)
{
    static constexpr uint32_t CANDIDATES[] = {
        0x9f6f'0000u,
        0x83ff'0000u,
        0x87ff'0000u,
        0x8bff'0000u,
        0x97ff'0000u,
    };

    uint32_t tramp_sz = (uint32_t)((uintptr_t)boot_trampoline_end - (uintptr_t)boot_trampoline);
    if (tramp_sz > TRAMP_PARAMS_OFF) {
        return false;
    }

    for (uint32_t i = 0u; i < (uint32_t)(sizeof(CANDIDATES) / sizeof(CANDIDATES[0])); i++) {
        if (exec_addr_is_safe(CANDIDATES[i], 4096u, avoid_a, avoid_a_size, avoid_b, avoid_b_size)) {
            *out_addr = CANDIDATES[i];
            return true;
        }
    }
    return false;
}

[[noreturn]] void exec_jump_relocated(const exec_params_t *params, uint32_t tramp_page)
{
    uint32_t tramp_sz = (uint32_t)((uintptr_t)boot_trampoline_end - (uintptr_t)boot_trampoline);
    if (tramp_sz > TRAMP_PARAMS_OFF) {
        for (;;) {
        }
    }

    uint8_t *dst_code = (uint8_t *)(uintptr_t)tramp_page;
    for (uint32_t i = 0u; i < tramp_sz; i++) {
        dst_code[i] = boot_trampoline[i];
    }

    exec_params_t *dst_params = (exec_params_t *)(uintptr_t)(tramp_page + TRAMP_PARAMS_OFF);
    *dst_params = *params;

    exec_via_trampoline(tramp_page, dst_params);
}
