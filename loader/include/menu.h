#pragma once

#include <config.h>

uint32_t menu_run(const loader_cfg_t *cfg,
                  boot_entry_t *entries,
                  uint32_t count,
                  uint32_t default_idx,
                  bool allow_autoboot);
