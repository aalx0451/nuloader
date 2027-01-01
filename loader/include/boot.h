#pragma once

#include <config.h>
#include <macho.h>

bool boot_execute(const boot_entry_t *entry);
bool boot_execute_nowait(const boot_entry_t *entry, const char **err_msg);
bool boot_xnu_from_fs(const char *kernel_path,
                      const char *dt_path,
                      const char *bootargs,
                      const char **err_msg);
bool boot_xnu_mem(const macho_image_t *img,
                  const void *dt_src,
                  uint32_t dt_raw_size,
                  const void *rd_src,
                  uint32_t rd_size,
                  const char *bootargs,
                  const uint8_t *ticket_hash,
                  bool debug_enabled,
                  bool quiesce_display,
                  const char **err_msg);
