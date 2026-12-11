/**
 * @file gui_rlcd.c
 * @brief Inicializacion de LVGL con doble buffer en PSRAM, bus SPI2/ST7305 y refresco parcial.
 */

#include "gui_rlcd.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include <stdio.h>
#include <string.h>

#define RLCD_WIDTH        300
#define RLCD_HEIGHT       400
#define RLCD_BUF_LINES    50
#define RLCD_BUF_PIXELS   (RLCD_WIDTH * RLCD_BUF_LINES)

/* Pinout RLCD 4.2" ST7305 segun SAD */
#define RLCD_SPI_HOST     SPI2_HOST
#define RLCD_PIN_SCK      GPIO_NUM_11
#define RLCD_PIN_MOSI     GPIO_NUM_12
#define RLCD_PIN_CS       GPIO_NUM_40
#define RLCD_PIN_DC       GPIO_NUM_5
#define RLCD_PIN_TE       GPIO_NUM_6
#define RLCD_PIN_RST      GPIO_NUM_41
#define RLCD_SPI_CLOCK_HZ (32 * 1000 * 1000)

static const char *TAG = "gui_rlcd";
static lv_color_t *s_psram_buf_a = NULL;
static lv_color_t *s_psram_buf_b = NULL;
static lv_disp_draw_buf_t s_draw_buf;
static lv_disp_drv_t s_disp_drv;
static spi_device_handle_t s_spi_dev = NULL;
static bool s_spi_ready = false;

static lv_obj_t *s_status_label = NULL;
static lv_obj_t *s_card_header_label = NULL;
static lv_obj_t *s_card_body_label = NULL;

static uint32_t lvgl_tick_cb(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

static void rlcd_spi_pre_transfer_cb(spi_transaction_t *t)
{
    int dc_level = (int)(intptr_t)t->user;
    gpio_set_level(RLCD_PIN_DC, dc_level);
}

static esp_err_t rlcd_send_cmd(uint8_t cmd)
{
    if (!s_spi_ready || !s_spi_dev) {
        return ESP_OK;
    }
    spi_transaction_t t = {0};
    t.length = 8;
    t.tx_buffer = &cmd;
    t.user = (void *)(intptr_t)0;
    return spi_device_polling_transmit(s_spi_dev, &t);
}

static esp_err_t rlcd_send_data(const uint8_t *data, size_t len)
{
    if (!s_spi_ready || !s_spi_dev || !data || len == 0) {
        return ESP_OK;
    }
    spi_transaction_t t = {0};
    t.length = len * 8;
    t.tx_buffer = data;
    t.user = (void *)(intptr_t)1;
    return spi_device_polling_transmit(s_spi_dev, &t);
}

static esp_err_t rlcd_hw_init(void)
{
    gpio_config_t out_cfg = {
        .pin_bit_mask = (1ULL << RLCD_PIN_DC) | (1ULL << RLCD_PIN_RST),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    esp_err_t err = gpio_config(&out_cfg);
    if (err != ESP_OK) {
        return err;
    }

    gpio_config_t in_cfg = {
        .pin_bit_mask = (1ULL << RLCD_PIN_TE),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    err = gpio_config(&in_cfg);
    if (err != ESP_OK) {
        return err;
    }

    gpio_set_level(RLCD_PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(RLCD_PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(50));

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = RLCD_PIN_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = RLCD_PIN_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = RLCD_BUF_PIXELS * sizeof(lv_color_t) + 64
    };
    err = spi_bus_initialize(RLCD_SPI_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "Error inicializando bus SPI2: %s", esp_err_to_name(err));
        return err;
    }

    spi_device_interface_config_t dev_cfg = {
        .clock_speed_hz = RLCD_SPI_CLOCK_HZ,
        .mode = 0,
        .spics_io_num = RLCD_PIN_CS,
        .queue_size = 4,
        .pre_cb = rlcd_spi_pre_transfer_cb
    };
    err = spi_bus_add_device(RLCD_SPI_HOST, &dev_cfg, &s_spi_dev);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Error agregando dispositivo ST7305 en SPI2: %s", esp_err_to_name(err));
        return err;
    }

    s_spi_ready = true;
    /* Secuencia base de habilitacion / refresco de panel RLCD ST7305 */
    rlcd_send_cmd(0x11); /* Sleep out / wake */
    rlcd_send_cmd(0x29); /* Display on */
    ESP_LOGI(TAG, "Bus SPI2 ST7305 configurado (SCK=%d, MOSI=%d, CS=%d, DC=%d, RST=%d, TE=%d)",
             RLCD_PIN_SCK, RLCD_PIN_MOSI, RLCD_PIN_CS, RLCD_PIN_DC, RLCD_PIN_RST, RLCD_PIN_TE);
    return ESP_OK;
}

static void st7305_flush_partial_cb(lv_disp_drv_t *disp_drv, const lv_area_t *area, lv_color_t *color_p)
{
    uint32_t w = (uint32_t)(area->x2 - area->x1 + 1);
    uint32_t h = (uint32_t)(area->y2 - area->y1 + 1);
    size_t byte_len = (size_t)w * h * sizeof(lv_color_t);

    if (s_spi_ready && color_p && byte_len > 0) {
        uint8_t col_cmd[4] = {
            (uint8_t)(area->x1 >> 8), (uint8_t)(area->x1 & 0xFF),
            (uint8_t)(area->x2 >> 8), (uint8_t)(area->x2 & 0xFF)
        };
        uint8_t row_cmd[4] = {
            (uint8_t)(area->y1 >> 8), (uint8_t)(area->y1 & 0xFF),
            (uint8_t)(area->y2 >> 8), (uint8_t)(area->y2 & 0xFF)
        };
        rlcd_send_cmd(0x2A);
        rlcd_send_data(col_cmd, sizeof(col_cmd));
        rlcd_send_cmd(0x2B);
        rlcd_send_data(row_cmd, sizeof(row_cmd));
        rlcd_send_cmd(0x2C);
        rlcd_send_data((const uint8_t *)color_p, byte_len);
    }

    ESP_LOGD(TAG, "Refresco parcial ST7305 SPI DMA region (%d,%d)-(%d,%d)",
             (int)area->x1, (int)area->y1, (int)area->x2, (int)area->y2);
    lv_disp_flush_ready(disp_drv);
}

esp_err_t gui_rlcd_init(void)
{
    esp_err_t hw_err = rlcd_hw_init();
    if (hw_err != ESP_OK) {
        ESP_LOGW(TAG, "Continuando con LVGL en modo fallback sin hardware SPI activo (%s)",
                 esp_err_to_name(hw_err));
    }

    lv_init();
    lv_tick_set_cb(lvgl_tick_cb);

    s_psram_buf_a = heap_caps_malloc(RLCD_BUF_PIXELS * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
    s_psram_buf_b = heap_caps_malloc(RLCD_BUF_PIXELS * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
    if (!s_psram_buf_a || !s_psram_buf_b) {
        ESP_LOGW(TAG, "PSRAM no disponible o llena; usando heap interno para buffers LVGL");
        if (!s_psram_buf_a) {
            s_psram_buf_a = heap_caps_malloc(RLCD_BUF_PIXELS * sizeof(lv_color_t), MALLOC_CAP_DEFAULT);
        }
        if (!s_psram_buf_b) {
            s_psram_buf_b = heap_caps_malloc(RLCD_BUF_PIXELS * sizeof(lv_color_t), MALLOC_CAP_DEFAULT);
        }
        if (!s_psram_buf_a || !s_psram_buf_b) {
            ESP_LOGE(TAG, "Error asignando buffers LVGL");
            return ESP_ERR_NO_MEM;
        }
    }

    lv_disp_draw_buf_init(&s_draw_buf, s_psram_buf_a, s_psram_buf_b, RLCD_BUF_PIXELS);

    lv_disp_drv_init(&s_disp_drv);
    s_disp_drv.hor_res = RLCD_WIDTH;
    s_disp_drv.ver_res = RLCD_HEIGHT;
    s_disp_drv.flush_cb = st7305_flush_partial_cb;
    s_disp_drv.draw_buf = &s_draw_buf;
    lv_disp_t *disp = lv_disp_drv_register(&s_disp_drv);
    if (!disp) {
        ESP_LOGE(TAG, "Error registrando display LVGL");
        return ESP_FAIL;
    }

    lv_obj_t *scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, lv_color_white(), 0);

    lv_obj_t *top_bar = lv_obj_create(scr);
    lv_obj_set_size(top_bar, RLCD_WIDTH, 48);
    lv_obj_set_pos(top_bar, 0, 0);
    lv_obj_set_style_bg_color(top_bar, lv_color_white(), 0);
    lv_obj_set_style_border_width(top_bar, 1, 0);
    lv_obj_set_style_border_color(top_bar, lv_color_black(), 0);
    lv_obj_clear_flag(top_bar, LV_OBJ_FLAG_SCROLLABLE);

    s_status_label = lv_label_create(top_bar);
    lv_label_set_text(s_status_label, "18:07 | 22.4C 52% | BAT 94% | AP");
    lv_obj_set_style_text_color(s_status_label, lv_color_black(), 0);
    lv_obj_align(s_status_label, LV_ALIGN_LEFT_MID, 6, 0);

    lv_obj_t *card = lv_obj_create(scr);
    lv_obj_set_size(card, RLCD_WIDTH - 24, RLCD_HEIGHT - 84);
    lv_obj_set_pos(card, 12, 64);
    lv_obj_set_style_bg_color(card, lv_color_white(), 0);
    lv_obj_set_style_border_width(card, 2, 0);
    lv_obj_set_style_border_color(card, lv_color_black(), 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    s_card_header_label = lv_label_create(card);
    lv_label_set_text(s_card_header_label, "[P1] Sistema — Nodo RLCD");
    lv_obj_set_style_text_color(s_card_header_label, lv_color_black(), 0);
    lv_obj_align(s_card_header_label, LV_ALIGN_TOP_LEFT, 8, 8);

    s_card_body_label = lv_label_create(card);
    lv_label_set_long_mode(s_card_body_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_card_body_label, RLCD_WIDTH - 52);
    lv_label_set_text(s_card_body_label, "Listo para recibir notificaciones y gestionar descanso visual.");
    lv_obj_set_style_text_color(s_card_body_label, lv_color_black(), 0);
    lv_obj_align(s_card_body_label, LV_ALIGN_TOP_LEFT, 8, 42);

    ESP_LOGI(TAG, "LVGL inicializado con doble buffer parcial (2 x %d px)", RLCD_BUF_PIXELS);
    return ESP_OK;
}

void gui_rlcd_update_notification(const notif_item_t *item)
{
    if (!item || !s_card_header_label || !s_card_body_label) return;
    char header[96];
    snprintf(header, sizeof(header), "[P%u] %s — %s", item->priority, item->app, item->sender);
    lv_label_set_text(s_card_header_label, header);
    lv_label_set_text(s_card_body_label, item->message);
    ESP_LOGI(TAG, "LVGL tarjeta actualizada -> %s: %s", header, item->message);
}

void gui_rlcd_update_status_bar(const sensor_reading_t *reading, bool wifi_ok)
{
    if (!reading || !s_status_label) return;
    char line[96];
    snprintf(line, sizeof(line), "%02u:%02u | %.1fC %.0f%% | BAT %u%% | %s",
             reading->hour, reading->minute,
             reading->temperature_c, reading->humidity_pct,
             reading->battery_pct, wifi_ok ? "WIFI" : "AP");
    lv_label_set_text(s_status_label, line);
}

void gui_rlcd_tick(void)
{
    lv_timer_handler();
}
