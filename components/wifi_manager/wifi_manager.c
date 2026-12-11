#include "wifi_manager.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs.h"
#include <string.h>

#define MAX_STA_RETRIES 5

static const char *TAG = "wifi_manager";
static bool s_sta_connected = false;
static bool s_ap_active = false;
static int s_retry_count = 0;
static char s_ap_ssid[33] = "ESP32-EINK-SETUP";
static char s_ap_pass[65] = "12345678";

static void start_softap(void)
{
    wifi_config_t ap_cfg = {0};
    strlcpy((char *)ap_cfg.ap.ssid, s_ap_ssid, sizeof(ap_cfg.ap.ssid));
    ap_cfg.ap.ssid_len = (uint8_t)strlen(s_ap_ssid);
    ap_cfg.ap.channel = 1;
    ap_cfg.ap.max_connection = 4;

    if (strlen(s_ap_pass) >= 8) {
        strlcpy((char *)ap_cfg.ap.password, s_ap_pass, sizeof(ap_cfg.ap.password));
        ap_cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    } else {
        ap_cfg.ap.authmode = WIFI_AUTH_OPEN;
    }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg));
    s_ap_active = true;
    ESP_LOGW(TAG, "Modo AP activo SSID='%s'", s_ap_ssid);
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_data;

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        s_sta_connected = false;
        if (s_retry_count < MAX_STA_RETRIES) {
            s_retry_count++;
            ESP_LOGW(TAG, "Reintentando conexion Wi-Fi STA (%d/%d)...", s_retry_count, MAX_STA_RETRIES);
            esp_wifi_connect();
        } else if (!s_ap_active) {
            start_softap();
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        s_sta_connected = true;
        s_retry_count = 0;
        ESP_LOGI(TAG, "Conectado a red Wi-Fi STA con IP asignada");
    }
}

static bool load_sta_credentials_nvs(char *ssid_out, size_t ssid_len, char *pass_out, size_t pass_len)
{
    nvs_handle_t handle;
    if (nvs_open("wifi_cfg", NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }
    size_t s_len = ssid_len;
    size_t p_len = pass_len;
    esp_err_t e1 = nvs_get_str(handle, "ssid", ssid_out, &s_len);
    esp_err_t e2 = nvs_get_str(handle, "pass", pass_out, &p_len);
    nvs_close(handle);
    return (e1 == ESP_OK && e2 == ESP_OK && strlen(ssid_out) > 0);
}

esp_err_t wifi_manager_init(const char *ap_ssid, const char *ap_password)
{
    if (ap_ssid && strlen(ap_ssid) > 0) {
        strlcpy(s_ap_ssid, ap_ssid, sizeof(s_ap_ssid));
    }
    if (ap_password) {
        strlcpy(s_ap_pass, ap_password, sizeof(s_ap_pass));
    }

    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }

    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }

    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));

    char sta_ssid[33] = {0};
    char sta_pass[65] = {0};
    if (load_sta_credentials_nvs(sta_ssid, sizeof(sta_ssid), sta_pass, sizeof(sta_pass))) {
        wifi_config_t sta_cfg = {0};
        strlcpy((char *)sta_cfg.sta.ssid, sta_ssid, sizeof(sta_cfg.sta.ssid));
        strlcpy((char *)sta_cfg.sta.password, sta_pass, sizeof(sta_cfg.sta.password));
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_cfg));
        ESP_ERROR_CHECK(esp_wifi_start());
        ESP_LOGI(TAG, "Intentando conexion Wi-Fi STA hacia '%s'", sta_ssid);
    } else {
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
        ESP_ERROR_CHECK(esp_wifi_start());
        start_softap();
    }

    return ESP_OK;
}

bool wifi_manager_is_connected(void)
{
    return s_sta_connected || s_ap_active;
}

int wifi_manager_get_rssi(void)
{
    if (s_sta_connected) {
        wifi_ap_record_t ap_info = {0};
        if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
            return ap_info.rssi;
        }
    }
    return -50;
}
