#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "gui_rlcd.h"
#include "http_server.h"
#include "peripherals.h"
#include "power_mgmt.h"
#include "visual_rest.h"
#include "wifi_manager.h"

static const char *TAG = "main";
static QueueHandle_t s_queue_notif = NULL;
static SemaphoreHandle_t s_mutex_i2c = NULL;

static void vTaskHttpServer(void *arg)
{
    (void)arg;
    http_server_start(s_queue_notif);
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

static void vTaskLVGLRender(void *arg)
{
    (void)arg;
    notif_item_t item;
    bool last_rest_due = false;

    while (1) {
        if (xQueueReceive(s_queue_notif, &item, pdMS_TO_TICKS(50)) == pdTRUE) {
            gui_rlcd_update_notification(&item);
            power_mgmt_notify_activity();
        }

        visual_rest_tick();
        bool due = visual_rest_is_due();
        if (due && !last_rest_due) {
            notif_item_t rest_msg = {
                .app = "DescansoVisual",
                .sender = "Sistema",
                .message = "Pausa visual recomendada: mira a 6 m durante 20 s.",
                .priority = 4,
                .timestamp = 0
            };
            gui_rlcd_update_notification(&rest_msg);
        }
        last_rest_due = due;

        gui_rlcd_tick();
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static void vTaskPowerManager(void *arg)
{
    (void)arg;
    while (1) {
        power_mgmt_step();
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

static void vTaskSensorRead(void *arg)
{
    (void)arg;
    while (1) {
        sensor_reading_t reading = {0};
        if (s_mutex_i2c == NULL || xSemaphoreTake(s_mutex_i2c, pdMS_TO_TICKS(200)) == pdTRUE) {
            peripherals_read_sensors(&reading);
            if (s_mutex_i2c != NULL) {
                xSemaphoreGive(s_mutex_i2c);
            }
            gui_rlcd_update_status_bar(&reading, wifi_manager_is_connected());
        }
        vTaskDelay(pdMS_TO_TICKS(60000));
    }
}

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    s_mutex_i2c = xSemaphoreCreateMutex();
    s_queue_notif = xQueueCreate(20, sizeof(notif_item_t));
    if (!s_queue_notif) {
        ESP_LOGE(TAG, "Error creando xQueueNotif");
        return;
    }

    ESP_ERROR_CHECK(peripherals_init(s_mutex_i2c));
    ESP_ERROR_CHECK(power_mgmt_init());
    ESP_ERROR_CHECK(visual_rest_init(1200U));
    ESP_ERROR_CHECK(wifi_manager_init("ESP32-EINK-SETUP", "12345678"));
    ESP_ERROR_CHECK(gui_rlcd_init());

    sensor_reading_t initial = {0};
    if (s_mutex_i2c == NULL || xSemaphoreTake(s_mutex_i2c, pdMS_TO_TICKS(200)) == pdTRUE) {
        peripherals_read_sensors(&initial);
        if (s_mutex_i2c != NULL) {
            xSemaphoreGive(s_mutex_i2c);
        }
    }
    gui_rlcd_update_status_bar(&initial, wifi_manager_is_connected());

    xTaskCreatePinnedToCore(vTaskHttpServer, "vTaskHttpServer", 6144, NULL, 5, NULL, 0);
    xTaskCreatePinnedToCore(vTaskLVGLRender, "vTaskLVGLRender", 6144, NULL, 4, NULL, 1);
    xTaskCreatePinnedToCore(vTaskPowerManager, "vTaskPowerManager", 3072, NULL, 2, NULL, 1);
    xTaskCreatePinnedToCore(vTaskSensorRead, "vTaskSensorRead", 4096, NULL, 1, NULL, 1);

    ESP_LOGI(TAG, "Sistema inicializado (ESP32-S3 + RLCD 4.2 + FreeRTOS + LVGL)");
}
