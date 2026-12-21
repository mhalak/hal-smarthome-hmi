# CommunicationAdapter (#16): portable C++ core plus the ESP-IDF service in esp/.
# The portable sources have no ESP-IDF dependency and are also built by the host tests.
# The service is compiled into every build but stays inert unless CONFIG_HMI_COMM_ENABLE
# is set and the installation is assigned in NVS.
idf_component_register(
    SRCS "src/communication_adapter.cpp" "src/communication_core.cpp" "src/communication_gmr.cpp"
         "src/communication_wire.cpp" "src/communication_energy_update.cpp"
         "src/communication_mqtt.cpp" "src/communication_mqtt_session.cpp" "src/communication_rtu.cpp" "src/communication_rtu_mapped.cpp" "src/communication_rtu_directory.cpp" "src/communication_rtu_mailbox.cpp" "src/communication_mqtt_named.cpp" "src/communication_manifest_stage.cpp" "src/communication_manifest_wire.cpp"
         "src/communication_rtu_framer.cpp" "src/communication_settings.cpp"
         "src/communication_uart.cpp"
         "src/gateway_relay.c" "esp/comm_service.c" "esp/comm_mqtt_driver.c"
    INCLUDE_DIRS "include"
    REQUIRES gmr
    PRIV_REQUIRES esp_driver_uart esp_timer nvs_flash log freertos
                  esp_wifi esp_netif esp_event mqtt esp-tls esp_hw_support
)
