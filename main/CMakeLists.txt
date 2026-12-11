idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES
        nvs_flash
        gui_rlcd
        http_server
        peripherals
        power_mgmt
        visual_rest
        wifi_manager
)
