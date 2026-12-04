#pragma once

#include <stdint.h>

typedef struct {
    uint64_t start_ticks;
    uint64_t delta_ticks;
} timer_timeout_t;

uint64_t timer_ticks(void);
void timer_delay_us(uint32_t us);
timer_timeout_t timer_timeout_start_us(uint32_t us);
bool timer_timeout_expired(timer_timeout_t timeout);
