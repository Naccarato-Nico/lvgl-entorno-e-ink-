#include "power_mgmt.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_timer.h"

static const char *TAG = "power_mgmt";
static volatile int64_t s_last_activity_us = 0;

esp_err_t power_mgmt_init(void)
{
    s_last_activity_us = esp_timer_get_time();
#if CONFIG_PM_ENABLE
    esp_pm_config_t pm_cfg = {
        .max_freq_mhz = 240,
        .min_freq_mhz = 80,
        .light_sleep_enable = false
    };
    esp_err_t err = esp_pm_configure(&pm_cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "No se pudo aplicar esp_pm_configure: %s", esp_err_to_name(err));
    }
#endif
    ESP_LOGI(TAG, "Gestion de energia inicializada (escalado 240/80 MHz y seguimiento de inactividad)");
    return ESP_OK;
}

void power_mgmt_notify_activity(void)
{
    s_last_activity_us = esp_timer_get_time();
}

void power_mgmt_step(void)
{
    (void)power_mgmt_get_mode_label();
}

const char *power_mgmt_get_mode_label(void)
{
    int64_t idle_s = (esp_timer_get_time() - s_last_activity_us) / 1000000LL;
    if (idle_s > 60) {
        return "LOW_POWER";
    }
    if (idle_s > 30) {
        return "IDLE";
    }
    return "ACTIVE";
}
