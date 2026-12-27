#pragma once

#include <stdint.h>

void mmu_init();
bool mmu_quiesce_l1_and_pl310();
void mmu_dcache_clean_range(const void *addr, uint32_t len);
void mmu_dcache_invalidate_range(void *addr, uint32_t len);
void mmu_dcache_clean_invalidate_range(void *addr, uint32_t len);
