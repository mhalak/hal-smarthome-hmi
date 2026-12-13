# ESP-IDF 5.5.6 restarts GDMA at buffer 0 but keeps the old EOF parity
# in the forced path. After an odd callback count it refills the wrong
# buffer until another odd frame. Mirror the conditional path's reset.
# Compile a private build-tree copy. Never edit the installed SDK.
if(CONFIG_IDF_TARGET_ESP32S3 AND CONFIG_LCD_RGB_RESTART_IN_VSYNC)
    idf_component_get_property(lcd_dir esp_lcd COMPONENT_DIR)
    idf_component_get_property(lcd_lib esp_lcd COMPONENT_LIB)
    set(driver "${lcd_dir}/rgb/esp_lcd_panel_rgb.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${driver}")
    file(READ "${driver}" source)
    set(anchor "#if CONFIG_LCD_RGB_RESTART_IN_VSYNC\n    do_restart = true;\n#else")
    string(FIND "${source}" "${anchor}" found)
    if(found EQUAL -1 OR NOT source MATCHES "bb_eof_count % RGB_LCD_PANEL_BOUNCE_BUF_NUM")
        message(FATAL_ERROR "Review the RGB restart workaround against this ESP-IDF driver (#109)")
    endif()
    string(REPLACE "${anchor}" [=[#if CONFIG_LCD_RGB_RESTART_IN_VSYNC
    do_restart = true;
    portENTER_CRITICAL_ISR(&panel->spinlock);
    const unsigned completed = panel->bb_eof_count;
    panel->bb_eof_count = 0;
    portEXIT_CRITICAL_ISR(&panel->spinlock);
    hmi_rgb_scan_note(completed, panel->expect_eof_count);
#else]=] patched "${source}")
    set(local_driver "${CMAKE_CURRENT_BINARY_DIR}/esp_lcd_panel_rgb.c")
    string(PREPEND patched [=[#include "esp_attr.h"
#include "hmi_rgb_scan.h"
DRAM_ATTR hmi_rgb_scan_t hmi_rgb_scan;
]=])
    file(CONFIGURE OUTPUT "${local_driver}" CONTENT "${patched}" @ONLY)
    set_source_files_properties("${driver}" TARGET_DIRECTORY ${lcd_lib} PROPERTIES HEADER_FILE_ONLY TRUE)
    target_sources(${lcd_lib} PRIVATE "${local_driver}")
    target_include_directories(${lcd_lib} PRIVATE "${lcd_dir}/rgb"
        "${CMAKE_CURRENT_LIST_DIR}/components/bsp/display_touch")
endif()
