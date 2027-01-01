# TFT is enabled only for the ESP32-WROOM-32D/32E PCB.
if(CONFIG_IDF_TARGET_ESP32)
    set(LYNRA_TFT_SOURCES "display_service.cpp" "display_config.cpp" "display_ble.cpp" "lynra_display.c" "st7735.c")
else()
    set(LYNRA_TFT_SOURCES "")
endif()

idf_component_register(
    SRCS
        ${LYNRA_TFT_SOURCES}
        "ble_interface.cpp"
        "device_access.cpp"
        "device_api.cpp"
        "device_config.cpp"
        "device_identity.cpp"
        "device_license.cpp"
        "firebase_action_publisher.cpp"
        "firebase_command_handler.cpp"
        "firebase_device_registry.cpp"
        "firebase_live_publisher.cpp"
        "firebase_monitor_config.cpp"
        "firebase_program_publisher.cpp"
        "firebase_session.cpp"
        "firebase_tls.cpp"
        "firmware_update.cpp"
        "lynra_protocol.cpp"
        "main.cpp"
        "modbus_slave.cpp"
        "plc_adapter.cpp"
        "plc_manager.cpp"
        "rtc_service.cpp"
        "rtc_ble.cpp"
        "rtc_clock_math.cpp"
        "models/rtc_condition_json.cpp"
        "plc_native/lynra_rtc_conditions.c"
        "plc_native/lynra_analog_conditions.c"
        "plc_program_store.cpp"
        "program_identity.cpp"
        "serial_interface.cpp"
        "wifi_config_store.cpp"
        "wifi_interface.cpp"
        "models/control_program.cpp"
        "plc_native/lynra_PLC_engine.c"
    INCLUDE_DIRS "." "../include" "models" "plc_native"
)
target_compile_options(${COMPONENT_LIB} PRIVATE
    -Wno-error=misleading-indentation
)
# Prototype-only analog injection; turn OFF for production builds.
# No analog test command can drive hardware outputs even when enabled.
option(LYNRA_ANALOG_BENCH "Enable analog commissioning injection" ON)
if(LYNRA_ANALOG_BENCH)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE LYNRA_ANALOG_BENCH=1)
endif()
