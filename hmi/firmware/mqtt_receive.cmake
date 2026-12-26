# ESP-IDF 5.5.6 ties partial-packet failure to a single idle read poll.
# Adapt a private copy, retaining the ESP-MQTT task, parser and event loop.
if(CONFIG_HMI_COMM_ENABLE)
    idf_component_get_property(mqtt_dir mqtt COMPONENT_DIR)
    idf_component_get_property(mqtt_lib mqtt COMPONENT_LIB)
    set(client_file "${mqtt_dir}/esp-mqtt/mqtt_client.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${client_file}")
    file(READ "${client_file}" client_source)

    function(hmi_mqtt_replace anchor replacement)
        string(FIND "${client_source}" "${anchor}" first)
        string(FIND "${client_source}" "${anchor}" last REVERSE)
        if(first EQUAL -1 OR NOT first EQUAL last)
            message(FATAL_ERROR "Review MQTT receive workaround against this ESP-IDF version: ${anchor}")
        endif()
        string(REPLACE "${anchor}" "${replacement}" changed "${client_source}")
        set(client_source "${changed}" PARENT_SCOPE)
    endfunction()

    hmi_mqtt_replace("uint64_t last_retransmit = 0;"
        "hmi_mqtt_rx_t rx = {0};\n    uint64_t last_retransmit = 0;")
    hmi_mqtt_replace("mqtt_process_receive(esp_mqtt_client_handle_t client)"
        "mqtt_process_receive(esp_mqtt_client_handle_t client, hmi_mqtt_rx_t *rx)")
    hmi_mqtt_replace("mqtt_process_receive(client) == ESP_FAIL"
        "mqtt_process_receive(client, &rx) == ESP_FAIL")
    hmi_mqtt_replace([=[    if (recv == 0) {    // Timeout
        return ESP_OK;
    }
    if (recv == -1) {    // Mid-message timeout
        if (previous_in_buffer_read_len == client->mqtt_state.in_buffer_read_len) {
            // Report error only if didn't receive anything since previous iteration
            ESP_LOGE(TAG, "%s: Network timeout while reading MQTT message", __func__);
            return ESP_FAIL;
        }
        return ESP_OK;  // Treat as standard timeout (keep reading the message)
    }]=] [=[    if (recv >= -1 && !hmi_mqtt_rx_progress(rx, previous_in_buffer_read_len,
            client->mqtt_state.in_buffer_read_len, (uint32_t)platform_tick_get_ms())) {
        ESP_LOGE(TAG, "Incomplete MQTT packet expired after %u bytes",
                 (unsigned)client->mqtt_state.in_buffer_read_len);
        return ESP_FAIL;
    }
    if (recv == 0 || recv == -1) return ESP_OK;]=])

    # The input buffer fits every supported HMI packet. Only excess data
    # reaches this blocking path. Never treat a missing tail as success or
    # parse a delayed continuation as the header of the next message.
    hmi_mqtt_replace([=[            if (ret <= 0) {
                return esp_mqtt_handle_transport_read_error(ret, client, false) == 0 ? ESP_OK : ESP_FAIL;
            }]=] [=[            if (ret <= 0) {
                free(saved_msg_topic);
                esp_mqtt_handle_transport_read_error(ret, client, true);
                ESP_LOGE(TAG, "Incomplete oversized MQTT packet");
                return ESP_FAIL;
            }]=])
    hmi_mqtt_replace([=[msg_total_len - msg_read_len,
                                         client->config->network_timeout_ms);]=]
        "msg_total_len - msg_read_len, 0);")

    string(PREPEND client_source "#include \"mqtt_receive.h\"\n")
    set(local_client "${CMAKE_CURRENT_BINARY_DIR}/hmi_mqtt_client.c")
    file(CONFIGURE OUTPUT "${local_client}" CONTENT "${client_source}" @ONLY)
    set_source_files_properties("${client_file}" TARGET_DIRECTORY ${mqtt_lib} PROPERTIES HEADER_FILE_ONLY TRUE)
    target_sources(${mqtt_lib} PRIVATE "${local_client}")
    target_include_directories(${mqtt_lib} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/components/communication/esp")
endif()
