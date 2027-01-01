Host typed-DOM mock tests; not compiled by PlatformIO.
Example GCC host commands from C:\control (bash-style):
P=LynraControl_ESP_V2/LynraControl_ESP_V2
T=tools/iqm_host_tests
gcc -std=c11 -c "$P/src/plc_native/lynra_PLC_engine.c" -o /tmp/iqm_engine.o
gcc -std=c11 -c "$P/src/plc_native/lynra_rtc_conditions.c" -o /tmp/iqm_rtc.o
g++ -std=c++11 -I "$T/mock" -I "$P/src" -I "$P/include" "$P/src/models/control_program.cpp" "$P/src/plc_adapter.cpp" "$P/src/models/rtc_condition_json.cpp" "$T/test_iqm_adapter.cpp" /tmp/iqm_engine.o /tmp/iqm_rtc.o -lm -o /tmp/test_iqm_adapter
/tmp/test_iqm_adapter
