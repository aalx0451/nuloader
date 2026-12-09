#pragma once

#include <stdint.h>

constexpr uint32_t MAX_BOOT_ENTRIES = 16u;

typedef enum : uint32_t {
    BOOT_TYPE_RAW = 0u,
    BOOT_TYPE_REBOOT = 1u,
    BOOT_TYPE_XNU = 2u,
    BOOT_TYPE_UNKNOWN = 3u,
} boot_type_t;

typedef struct {
    uint32_t load_addr;
    uint32_t entry_addr;
    boot_type_t type;
    bool has_load_addr;
    bool has_entry_addr;
    bool quiesce_display;
    bool has_quiesce_display;
    bool debug;
    uint8_t pad[3];
    char id[64];
    char title[64];
    char kernel[256];
    char devicetree[256];
    char ramdisk[256];
    char bootargs[256];
} boot_entry_t;

typedef struct {
    uint32_t timeout_sec;
    char default_id[64];
    bool editor;
    uint8_t pad[3];
} loader_cfg_t;

void config_load_all(loader_cfg_t *cfg,
                     boot_entry_t *entries,
                     uint32_t max_entries,
                     uint32_t *out_count,
                     uint32_t *out_default_idx);

bool config_str_eq_ci(const char *a, const char *b);
uint32_t config_str_len(const char *s);
void config_str_copy(char *dst, uint32_t cap, const char *src);
