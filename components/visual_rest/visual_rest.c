#include "visual_rest.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "visual_rest";
static uint32_t s_interval_sec = 1200U;
static int64_t s_cycle_start_us = 0;
static bool s_due = false;

esp_err_t visual_rest_init(uint32_t work_interval_sec)
{
    if (work_interval_sec > 0) {
        s_interval_sec = work_interval_sec;
    }
    s_cycle_start_us = esp_timer_get_time();
    s_due = false;
    ESP_LOGI(TAG, "Descanso visual inicializado (%lu s)", (unsigned long)s_interval_sec);
    return ESP_OK;
}

void visual_rest_tick(void)
{
    uint32_t elapsed = (uint32_t)((esp_timer_get_time() - s_cycle_start_us) / 1000000ULL);
    if (elapsed >= s_interval_sec) {
        s_due = true;
    }
}

void visual_rest_acknowledge(void)
{
    s_cycle_start_us = esp_timer_get_time();
    s_due = false;
    ESP_LOGI(TAG, "Descanso visual confirmado y reiniciado");
}

uint32_t visual_rest_get_remaining_sec(void)
{
    uint32_t elapsed = (uint32_t)((esp_timer_get_time() - s_cycle_start_us) / 1000000ULL);
    if (elapsed >= s_interval_sec) {
        return 0U;
    }
    return s_interval_sec - elapsed;
}

bool visual_rest_is_due(void)
{
    return s_due;
}
