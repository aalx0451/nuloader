#pragma once

#include <stdint.h>

void mipi_dsim_init(void);
void mipi_dsim_quiesce(void);
void mipi_dsim_set_hs(bool enable);
void mipi_dsim_set_video(bool enable);
bool mipi_dsim_send_short(uint8_t type, uint8_t d0, uint8_t d1);
