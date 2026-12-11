#pragma once

#include "esp_err.h"
#include <stdbool.h>

esp_err_t wifi_manager_init(const char *ap_ssid, const char *ap_password);
bool wifi_manager_is_connected(void);
int wifi_manager_get_rssi(void);
