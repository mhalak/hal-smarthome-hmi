cmake_minimum_required(VERSION 3.16)
set(IDF_TARGET esp32s3)
set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/components/platform_services/configuration"
    "${CMAKE_CURRENT_LIST_DIR}/components/platform_services/system_manager"
    "${CMAKE_CURRENT_LIST_DIR}/components/platform_services/diagnostics"
    "${CMAKE_CURRENT_LIST_DIR}/components/platform_services/logger"
)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(smarthome_hmi_demo)
include(rgb_restart.cmake)
include(mqtt_receive.cmake)
