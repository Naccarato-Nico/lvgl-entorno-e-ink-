idf_component_register(
    SRCS "http_server.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server json peripherals power_mgmt visual_rest wifi_manager
)
