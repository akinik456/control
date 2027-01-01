cmake_minimum_required(VERSION 3.16)

project(LynraPLC C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_library(lynra_PLC_engine SHARED
    lynra_PLC_engine.c
    lynra_rtc_conditions.c
    lynra_analog_conditions.c
)

if(NOT MSVC)
    target_link_libraries(lynra_PLC_engine PRIVATE m)
endif()

target_compile_options(lynra_PLC_engine PRIVATE
    -Wall
    -Wextra
)

if(NOT ANDROID)
    enable_testing()

    add_executable(test_rtc_conditions test_rtc_conditions.c)
    target_link_libraries(test_rtc_conditions PRIVATE lynra_PLC_engine)
    add_test(NAME rtc_conditions COMMAND test_rtc_conditions)

    add_executable(test_rtc_engine test_rtc_engine.c)
    target_link_libraries(test_rtc_engine PRIVATE lynra_PLC_engine)
    add_test(NAME rtc_engine COMMAND test_rtc_engine)

    add_executable(test_onoff_retrigger_modes test_onoff_retrigger_modes.c)
    target_link_libraries(test_onoff_retrigger_modes PRIVATE lynra_PLC_engine)
    add_test(NAME onoff_retrigger_modes COMMAND test_onoff_retrigger_modes)

    add_executable(test_iqm test_iqm.c)
    target_link_libraries(test_iqm PRIVATE lynra_PLC_engine)
    add_test(NAME iqm COMMAND test_iqm)

    add_executable(test_analog test_analog.c)
    target_link_libraries(test_analog PRIVATE lynra_PLC_engine)
    add_test(NAME analog COMMAND test_analog)
endif()
