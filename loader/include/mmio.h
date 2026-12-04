#pragma once

#include <stdint.h>

static inline __attribute__((always_inline)) void mmio_barrier(void)
{
    __asm__ volatile("dmb sy" ::: "memory");
}

static inline void mmio_write32(uintptr_t addr, uint32_t val)
{
    mmio_barrier();
    *(volatile uint32_t *)addr = val;
}

static inline uint32_t mmio_read32(uintptr_t addr)
{
    uint32_t val = *(volatile uint32_t *)addr;
    mmio_barrier();
    return val;
}
