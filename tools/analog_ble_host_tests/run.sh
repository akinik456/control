#!/usr/bin/env bash
set -euo pipefail
P="$(cd "${1:?firmware project root required}" && pwd)"
H="$(cd "$(dirname "$0")" && pwd)"
B="$(mktemp -d)"
trap 'rm -rf "$B"' EXIT
E="$P/src/plc_native"
for name in lynra_PLC_engine lynra_rtc_conditions lynra_analog_conditions; do
  gcc -std=c11 -Wall -Wextra -I "$E" -c "$E/$name.c" -o "$B/$name.o"
done
S=("$P/src/models/control_program.cpp" "$P/src/plc_adapter.cpp" "$P/src/models/rtc_condition_json.cpp")
g++ -std=c++11 -I "$H/mock" -I "$P/src" -I "$P/include" "${S[@]}" "$H/test_iqm_adapter.cpp" "$B/"*.o -lm -o "$B/iqm"
"$B/iqm"
for bench in 1 0; do
  g++ -std=c++11 -DLYNRA_ANALOG_BENCH=$bench -I "$H/mock" -I "$P/src" -I "$P/include" "$P/src/plc_manager.cpp" "${S[@]}" "$H/test_analog_manager.cpp" "$B/"*.o -lm -o "$B/analog"
  "$B/analog"
done
