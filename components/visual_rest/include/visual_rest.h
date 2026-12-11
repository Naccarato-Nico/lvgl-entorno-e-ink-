#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

esp_err_t visual_rest_init(uint32_t work_interval_sec);
void visual_rest_tick(void);
void visual_rest_acknowledge(void);
uint32_t visual_rest_get_remaining_sec(void);
bool visual_rest_is_due(void);
