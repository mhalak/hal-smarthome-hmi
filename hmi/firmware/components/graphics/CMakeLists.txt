idf_component_register(SRCS "graphics_port.c" "graphics_lifecycle.c"
    INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "private"
    PRIV_REQUIRES bsp espressif__esp_lvgl_adapter lvgl__lvgl)
