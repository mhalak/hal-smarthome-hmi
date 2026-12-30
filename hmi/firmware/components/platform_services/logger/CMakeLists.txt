idf_component_register(SRCS "logger.c" "logger_esp.c" "hmi_timeline.c"
    INCLUDE_DIRS "include" PRIV_REQUIRES log esp_timer freertos)
