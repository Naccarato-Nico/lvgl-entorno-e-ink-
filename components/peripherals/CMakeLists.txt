idf_component_register(
    SRCS "peripherals.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_gpio esp_driver_i2c esp_adc esp_timer
)
