#pragma once

#include <stdint.h>

constexpr uint32_t MACHO_MAX_SEGS = 16u;

typedef struct {
    char name[16];
    uint32_t paddr;
    uint32_t size;
} macho_seg_t;

typedef struct {
    macho_seg_t segs[MACHO_MAX_SEGS];
    uint32_t seg_count;
    uint32_t virt_base;
    uint32_t phys_base;
    uint32_t min_paddr;
    uint32_t max_paddr;
    uint32_t entry_phys;
} macho_image_t;

bool macho_load(const char *path, uint32_t phys_base, macho_image_t *out, const char **err_msg);
bool macho_load_mem(const void *buf,
                    uint32_t buf_size,
                    uint32_t phys_base,
                    macho_image_t *out,
                    const char **err_msg);
