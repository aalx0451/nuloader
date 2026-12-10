#pragma once

#include <macho.h>

#include <stdint.h>

typedef struct {
    uint8_t *buf;
    uint32_t size;
    uint32_t cap;
} dt_tree_t;

bool dt_init(dt_tree_t *dt, void *buf, uint32_t raw_size, uint32_t cap);
bool dt_add_memory_map(dt_tree_t *dt, const char *name, uint32_t addr, uint32_t size);
void dt_set_debug_enabled(dt_tree_t *dt, bool enabled);
void dt_set_root_ticket_hash(dt_tree_t *dt, const uint8_t hash[20]);
bool dt_patch_s5l8940x(dt_tree_t *dt,
                       const macho_image_t *img,
                       uint32_t vram_addr,
                       uint32_t vram_size,
                       uint32_t pram_addr,
                       uint32_t pram_size,
                       uint32_t v_rotate_deg,
                       uint32_t v_scale);
