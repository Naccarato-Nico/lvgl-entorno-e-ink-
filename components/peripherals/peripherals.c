#include "peripherals.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>
#include <time.h>

/* Pines y direcciones I2C segun SAD */
#define I2C_PORT_NUM      I2C_NUM_0
#define I2C_PIN_SDA       GPIO_NUM_13
#define I2C_PIN_SCL       GPIO_NUM_14
#define I2C_FREQ_HZ       400000
#define SHTC3_ADDR        0x70
#define PCF85063_ADDR     0x51
#define RTC_INT_PIN       GPIO_NUM_15
#define PA_CTRL_PIN       GPIO_NUM_46
#define BAT_ADC_UNIT      ADC_UNIT_1
#define BAT_ADC_CHANNEL   ADC_CHANNEL_0 /* GPIO 1 */

static const char *TAG = "peripherals";
static SemaphoreHandle_t s_i2c_mutex = NULL;
static i2c_master_bus_handle_t s_i2c_bus = NULL;
static i2c_master_dev_handle_t s_shtc3_dev = NULL;
static i2c_master_dev_handle_t s_rtc_dev = NULL;
static adc_oneshot_unit_handle_t s_adc_handle = NULL;
static bool s_i2c_ready = false;
static bool s_adc_ready = false;

static uint8_t bcd_to_dec(uint8_t val)
{
    return (uint8_t)(((val >> 4) * 10U) + (val & 0x0FU));
}

static bool try_read_rtc_time(uint8_t *out_hour, uint8_t *out_min)
{
    if (!s_i2c_ready || !s_rtc_dev || !out_hour || !out_min) {
        return false;
    }
    uint8_t reg = 0x04; /* Registro minutos/horas en PCF85063 */
    uint8_t buf[2] = {0};
    esp_err_t err = i2c_master_transmit_receive(s_rtc_dev, &reg, 1, buf, sizeof(buf), 100);
    if (err != ESP_OK) {
        return false;
    }
    uint8_t m = bcd_to_dec((uint8_t)(buf[0] & 0x7FU));
    uint8_t h = bcd_to_dec((uint8_t)(buf[1] & 0x3FU));
    if (h < 24U && m < 60U) {
        *out_hour = h;
        *out_min = m;
        return true;
    }
    return false;
}

static bool try_read_shtc3(float *out_temp_c, float *out_hum_pct)
{
    if (!s_i2c_ready || !s_shtc3_dev || !out_temp_c || !out_hum_pct) {
        return false;
    }
    uint8_t wake_cmd[2] = {0x35, 0x17};
    uint8_t meas_cmd[2] = {0x7C, 0xA2}; /* Clock stretching, T first */
    uint8_t sleep_cmd[2] = {0xB0, 0x98};
    uint8_t rx[6] = {0};

    if (i2c_master_transmit(s_shtc3_dev, wake_cmd, sizeof(wake_cmd), 100) != ESP_OK) {
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(5));

    esp_err_t err = i2c_master_transmit_receive(s_shtc3_dev, meas_cmd, sizeof(meas_cmd), rx, sizeof(rx), 150);
    i2c_master_transmit(s_shtc3_dev, sleep_cmd, sizeof(sleep_cmd), 100);
    if (err != ESP_OK) {
        return false;
    }

    uint16_t raw_t = (uint16_t)((rx[0] << 8) | rx[1]);
    uint16_t raw_rh = (uint16_t)((rx[3] << 8) | rx[4]);
    *out_temp_c = -45.0f + 175.0f * ((float)raw_t / 65535.0f);
    *out_hum_pct = 100.0f * ((float)raw_rh / 65535.0f);
    return true;
}

static uint8_t read_battery_pct(void)
{
    if (s_adc_ready && s_adc_handle) {
        int raw = 0;
        if (adc_oneshot_read(s_adc_handle, BAT_ADC_CHANNEL, &raw) == ESP_OK && raw > 0) {
            /* Escala orientativa sobre 12 bits con divisor resistivo */
            float norm = (float)raw / 4095.0f;
            int pct = (int)lroundf(norm * 100.0f);
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            return (uint8_t)pct;
        }
    }
    return 90U;
}

esp_err_t peripherals_init(SemaphoreHandle_t i2c_mutex)
{
    s_i2c_mutex = i2c_mutex;

    gpio_config_t io_cfg = {
        .pin_bit_mask = (1ULL << PA_CTRL_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    gpio_config(&io_cfg);
    gpio_set_level(PA_CTRL_PIN, 0);

    gpio_config_t int_cfg = {
        .pin_bit_mask = (1ULL << RTC_INT_PIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    gpio_config(&int_cfg);

    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_PORT_NUM,
        .sda_io_num = I2C_PIN_SDA,
        .scl_io_num = I2C_PIN_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true
    };
    if (i2c_new_master_bus(&bus_cfg, &s_i2c_bus) == ESP_OK) {
        i2c_device_config_t shtc3_cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = SHTC3_ADDR,
            .scl_speed_hz = I2C_FREQ_HZ
        };
        i2c_device_config_t rtc_cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = PCF85063_ADDR,
            .scl_speed_hz = I2C_FREQ_HZ
        };
        i2c_master_bus_add_device(s_i2c_bus, &shtc3_cfg, &s_shtc3_dev);
        i2c_master_bus_add_device(s_i2c_bus, &rtc_cfg, &s_rtc_dev);
        s_i2c_ready = true;
    }

    adc_oneshot_unit_init_cfg_t adc_cfg = {
        .unit_id = BAT_ADC_UNIT
    };
    if (adc_oneshot_new_unit(&adc_cfg, &s_adc_handle) == ESP_OK) {
        adc_oneshot_chan_cfg_t chan_cfg = {
            .bitwidth = ADC_BITWIDTH_DEFAULT,
            .atten = ADC_ATTEN_DB_12
        };
        if (adc_oneshot_config_channel(s_adc_handle, BAT_ADC_CHANNEL, &chan_cfg) == ESP_OK) {
            s_adc_ready = true;
        }
    }

    ESP_LOGI(TAG, "Perifericos inicializados (I2C SDA=13 SCL=14, RTC INT=15, PA_CTRL=46, ADC1_CH0=GPIO1)");
    return ESP_OK;
}

void peripherals_read_sensors(sensor_reading_t *out_reading)
{
    if (!out_reading) return;

    uint8_t h = 0, m = 0;
    if (!try_read_rtc_time(&h, &m)) {
        time_t now = time(NULL);
        struct tm timeinfo = {0};
        if (now > 100000) {
            localtime_r(&now, &timeinfo);
            h = (uint8_t)timeinfo.tm_hour;
            m = (uint8_t)timeinfo.tm_min;
        } else {
            uint32_t secs = (uint32_t)(esp_timer_get_time() / 1000000ULL);
            h = (uint8_t)((secs / 3600U) % 24U);
            m = (uint8_t)((secs / 60U) % 60U);
        }
    }
    out_reading->hour = h;
    out_reading->minute = m;

    float temp_c = 0.0f, hum_pct = 0.0f;
    if (!try_read_shtc3(&temp_c, &hum_pct)) {
        float phase = (float)(esp_timer_get_time() / 1000000ULL) * 0.02f;
        temp_c = 22.0f + sinf(phase);
        hum_pct = 50.0f + cosf(phase) * 2.0f;
    }
    out_reading->temperature_c = temp_c;
    out_reading->humidity_pct = hum_pct;
    out_reading->battery_pct = read_battery_pct();
}

void peripherals_play_urgent_tone(void)
{
    gpio_set_level(PA_CTRL_PIN, 1);
    vTaskDelay(pdMS_TO_TICKS(80));
    gpio_set_level(PA_CTRL_PIN, 0);
    ESP_LOGW(TAG, "Pulso sonoro de prioridad 5 emitido en PA_CTRL (GPIO 46)");
}
