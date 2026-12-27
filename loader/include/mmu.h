#pragma once

#include <stdint.h>

void mmu_init();
void mmu_dcache_disable_and_clean_all();
void mmu_dcache_clean_range(const void *addr, uint32_t len);
void mmu_dcache_invalidate_range(void *addr, uint32_t len);
void mmu_dcache_clean_invalidate_range(void *addr, uint32_t len);
