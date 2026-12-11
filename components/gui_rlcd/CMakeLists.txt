idf_component_register(
    SRCS "gui_rlcd.c"
    INCLUDE_DIRS "include"
    REQUIRES lvgl peripherals http_server esp_driver_spi esp_driver_gpio esp_timer
)
