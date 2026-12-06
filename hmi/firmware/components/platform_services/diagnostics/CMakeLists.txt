idf_component_register(SRCS "diagnostics_manager.cpp" "diagnostic_core.c" "diagnostic_legacy.c" "diagnostic_core_esp.c" INCLUDE_DIRS "include" PRIV_REQUIRES pthread esp_timer esp_system freertos)
