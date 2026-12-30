set(app_sources
    "gui_framework/hmi_popup.c"
    "gui_framework/gui_perf.c" "gui_framework/product_ui.c" "gui_framework/hmi_split_keyboard.c" "gui_framework/hmi_view_header.c" "gui_framework/hmi_dashboard.c" "gui_framework/gmr_explorer_model.c" "gui_framework/gmr_explorer_view.c"
    "settings/settings_view.c"
    "diagnostics/diagnostics_status_model.c"
    "energy/energy_overview.c" "energy/energy_live.c" "energy/energy_gmr.c"
    "water/water_overview.c" "heating/heating_overview.c"
    "vrf/vrf_overview.c"
    "cabinet/cabinet_overview.c" "cabinet/cabinet_graph.c" "cabinet/cabinet_details.c"
    "cabinet/cabinet_relay.c" "cabinet/cabinet_store.c"
    "climate_shared/indoor_zone_view.c" "climate_shared/climate_gmr.c"
)
if(CONFIG_HMI_LIVE_TELEMETRY_ONLY OR CONFIG_HMI_GATEWAY_VALVE)
    list(APPEND app_sources "settings/connection_view.c")
endif()
if(CONFIG_HMI_DEVELOPMENT_SIMULATOR)
    list(APPEND app_sources "energy/energy_bench_scenarios.c" "energy/energy_gmr_bench.c" "climate_shared/climate_gmr_bench.c")
endif()
idf_component_register(
    SRCS ${app_sources}
    INCLUDE_DIRS "gui_framework"
    PRIV_INCLUDE_DIRS "private" "settings" "diagnostics" "energy" "water" "heating" "vrf" "cabinet" "climate_shared" "navigation"
    PRIV_REQUIRES logger lvgl__lvgl configuration gmr diagnostics heap
)

# Explicit local opt-in. The generated index and resulting image are private.
if(DEFINED HMI_CABINET_FILE AND NOT HMI_CABINET_FILE STREQUAL "")
    get_filename_component(index_path "${HMI_CABINET_FILE}" REALPATH)
    if(NOT EXISTS "${index_path}" OR NOT index_path MATCHES "[.]inc$")
        message(FATAL_ERROR "Generate the private cabinet .inc using hmi/scripts/cabinet_export.py")
    endif()
    file(RELATIVE_PATH rel "${CMAKE_CURRENT_LIST_DIR}/../../../.." "${index_path}")
    if(NOT rel MATCHES "^[.][.]/" AND NOT IS_ABSOLUTE "${rel}")
        message(FATAL_ERROR "Keep the Cabinet inventory outside the repository")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE "HMI_CABINET_FILE=\"${index_path}\"")
endif()

# Optional manual setting for the read-only pressure regulator label.
if(DEFINED HMI_WATER_SETPOINT_BAR AND NOT HMI_WATER_SETPOINT_BAR STREQUAL "")
    if(NOT HMI_WATER_SETPOINT_BAR MATCHES "^[0-9][0-9]?([.][0-9])?$")
        message(FATAL_ERROR "HMI_WATER_SETPOINT_BAR must be a numeric value in bar")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        "HMI_WATER_SETPOINT_BAR=${HMI_WATER_SETPOINT_BAR}")
endif()

# Optional first trusted cumulative reading, local YYYYMMDDHHMM:litres.
if(HMI_WATER_FIRST_READING)
    if(NOT HMI_WATER_FIRST_READING MATCHES "^([1-9][0-9]+):(0|[1-9][0-9]*)([.][0-9]+)?$")
        message(FATAL_ERROR "Expected HMI_WATER_FIRST_READING=YYYYMMDDHHMM:litres")
    endif()
    set(first_stamp "${CMAKE_MATCH_1}")
    set(first_litres "${CMAKE_MATCH_2}${CMAKE_MATCH_3}")
    string(LENGTH "${first_stamp}" stamp_length)
    if(NOT stamp_length EQUAL 12 OR NOT first_stamp MATCHES "^[0-9]+(0[1-9]|1[0-2])(0[1-9]|[12][0-9]|3[01])([01][0-9]|2[0-3])[0-5][0-9]$")
        message(FATAL_ERROR "Invalid first water meter timestamp")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        "HMI_WATER_FIRST_STAMP=\"${first_stamp}\"" "HMI_WATER_FIRST_LITRES=${first_litres}")
endif()

# Optional short cartridge labels in physical pipe order.
foreach(position RANGE 1 3)
    set(key HMI_WATER_FILTER_${position})
    if(DEFINED ${key} AND NOT "${${key}}" STREQUAL "")
        string(LENGTH "${${key}}" label_length)
        if(label_length GREATER 10 OR NOT "${${key}}" MATCHES "^[A-Za-z0-9][A-Za-z0-9 .-]*$")
            message(FATAL_ERROR "${key} requires a short printable type label (max 10 characters)")
        endif()
        target_compile_definitions(${COMPONENT_LIB} PRIVATE "${key}=\"${${key}}\"")
    endif()
endforeach()
