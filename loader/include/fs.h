#pragma once

#include <stdint.h>

typedef enum : uint32_t {
    FS_TYPE_UNKNOWN = 0u,
    FS_TYPE_FILE = 1u,
    FS_TYPE_DIR = 2u,
    FS_TYPE_SYMLINK = 3u,
} fs_entry_type_t;

typedef struct {
    uint64_t size;
    uint32_t file_id;
    uint32_t valence;
    fs_entry_type_t type;
    uint16_t mode;
    uint16_t reserved;
} fs_stat_t;

typedef struct {
    uint64_t size;
    uint32_t file_id;
    uint32_t parent_id;
    fs_entry_type_t type;
    uint32_t mode;
    char name[256];
} fs_dir_entry_t;

typedef struct {
    uint64_t part_size;
    uint32_t block_size;
    uint32_t page_size;
    uint32_t data_vbs;
    uint32_t idx_pages;
    uint32_t open_vbs;
    uint32_t aes_mode;
    char volume_name[64];
} fs_info_t;

typedef struct {
    uint32_t start_block;
    uint32_t block_count;
} fs_extent_t;

typedef struct {
    uint64_t size;
    uint64_t pos;
    fs_extent_t extents[8];
    uint32_t file_id;
    uint32_t total_blocks;
    fs_entry_type_t type;
    uint16_t mode;
    bool valid;
    uint8_t reserved;
} fs_file_t;

typedef struct {
    uint32_t dir_id;
    uint32_t cur_node;
    uint16_t cur_rec;
    bool started;
    bool done;
} fs_dir_t;

typedef struct {
    uint32_t blocks_per_ce;
    uint32_t pages_per_blk;
    uint32_t ce_split;
    uint32_t cnt_ok;
    uint32_t cnt_blank;
    uint32_t cnt_err;
    uint32_t bbt_blk;
    uint32_t bbt_sp2;
    uint32_t bbt_sp3;
    uint32_t uniq_blk;
    uint32_t uniq_flash_sz;
    uint32_t uniq_magic;
    uint32_t sample_blk;
    uint32_t sample_w0;
} fs_syscfg_diag_t;

typedef bool (*fs_dir_cb_t)(const fs_dir_entry_t *entry, void *ctx);

bool fs_init(void);
bool fs_is_ready(void);
bool fs_get_info(fs_info_t *out);

bool fs_stat(const char *path, fs_stat_t *out);
bool fs_lstat(const char *path, fs_stat_t *out);
bool fs_exists(const char *path);
bool fs_is_file(const char *path);
bool fs_is_dir(const char *path);
bool fs_file_size(const char *path, uint64_t *out_size);
bool fs_readlink(const char *path, char *buf, uint32_t max_len, uint32_t *out_len);

bool fs_open(fs_file_t *file, const char *path);
bool fs_read(fs_file_t *file, void *buf, uint32_t len, uint32_t *out_read);
bool fs_seek(fs_file_t *file, uint64_t offset);
void fs_close(fs_file_t *file);

bool fs_read_at(const char *path, uint64_t offset, void *buf, uint32_t len, uint32_t *out_read);
bool fs_read_file(const char *path, void *buf, uint32_t max_len, uint32_t *out_len);

bool fs_dir_open(fs_dir_t *dir, const char *path);
bool fs_dir_next(fs_dir_t *dir, fs_dir_entry_t *out);
bool fs_list_dir(const char *path, fs_dir_cb_t cb, void *ctx);

uint32_t fs_nand_readid(void);

uint32_t fs_syscfg_key_count(void);
bool fs_syscfg_find(uint32_t tag, const void **out_data, uint32_t *out_size);
uint32_t fs_syscfg_copy(uint32_t tag, void *dst, uint32_t max_len);
void fs_syscfg_get_diag(fs_syscfg_diag_t *out);
