# CommunicationAdapter (#16): portable C++ core plus the ESP-IDF service in esp/.
# The portable sources have no ESP-IDF dependency and are also built by the host tests.
# The service is compiled into every build but stays inert unless CONFIG_HMI_COMM_ENABLE
# is set and the installation is assigned in NVS.
idf_component_register(
    SRCS "src/communication_adapter.cpp" "src/communication_core.cpp" "src/communication_gmr.cpp"
         "src/communication_wire.cpp" "src/communication_energy_update.cpp"
         "src/communication_mqtt.cpp" "src/communication_mqtt_session.cpp" "src/communication_rtu.cpp" "src/communication_rtu_mapped.cpp" "src/communication_rtu_directory.cpp" "src/communication_rtu_mailbox.cpp" "src/communication_mqtt_named.cpp" "src/communication_manifest_stage.cpp" "src/communication_manifest_wire.cpp"
         "src/communication_rtu_framer.cpp" "src/communication_settings.cpp"
         "src/communication_uart.cpp" "src/communication_water_rtu.cpp"
         "src/gateway_relay.c" "esp/comm_service.c" "esp/comm_mqtt_driver.c"
    INCLUDE_DIRS "include"
    REQUIRES gmr
    PRIV_REQUIRES esp_driver_uart esp_timer nvs_flash log freertos
                  esp_wifi esp_netif esp_event mqtt esp-tls esp_hw_support
)

if(CONFIG_HMI_HA_REGENERATION)
    target_sources(${COMPONENT_LIB} PRIVATE "src/ha_action.c")
endif()

# A panel belongs to one HA area. No area means always on.
if(DEFINED HMI_DISPLAY_AREA AND NOT HMI_DISPLAY_AREA STREQUAL "")
    string(LENGTH "${HMI_DISPLAY_AREA}" area_length)
    if(area_length GREATER 64 OR NOT "${HMI_DISPLAY_AREA}" MATCHES "^[a-z0-9][a-z0-9_-]*$")
        message(FATAL_ERROR "HMI_DISPLAY_AREA must be a single HA area ID (max 64 characters)")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE "HMI_DISPLAY_AREA=\"${HMI_DISPLAY_AREA}\"")
endif()

# Cabinet control is an explicit capability. The generic protocol has no
# per-output topic table and never falls back to legacy set messages.
option(HMI_CABINET_MQTT_COMMANDS "Use the Cabinet v1 command/result topics" OFF)
if(HMI_CABINET_MQTT_COMMANDS OR HMI_CABINET_ROUTES_FILE)
    if(NOT CONFIG_HMI_GATEWAY_VALVE OR NOT CONFIG_HMI_MAIN_VALVE_CONTROL OR
       CONFIG_HMI_LIVE_TELEMETRY_ONLY OR CONFIG_HMI_DEVELOPMENT_SIMULATOR)
        message(FATAL_ERROR "Cabinet control requires the commissioned gateway panel profile")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PUBLIC HMI_CABINET_CONTROL=1)
endif()
if(HMI_CABINET_MQTT_COMMANDS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE HMI_CABINET_MQTT_COMMANDS=1)
endif()
if(HMI_CABINET_ROUTES_FILE)
    get_filename_component(routes_path "${HMI_CABINET_ROUTES_FILE}" REALPATH)
    if(NOT EXISTS "${routes_path}")
        message(FATAL_ERROR "Missing private Cabinet route list")
    endif()
    file(RELATIVE_PATH rel "${PROJECT_DIR}/../.." "${routes_path}")
    if(NOT IS_ABSOLUTE "${rel}" AND NOT rel MATCHES "^\\.\\./")
        message(FATAL_ERROR "Keep physical routes outside the repository")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE "HMI_CABINET_ROUTES_FILE=\"${routes_path}\"")
endif()
