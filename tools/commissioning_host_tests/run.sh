#!/usr/bin/env bash
set -euo pipefail
# Run with installed firmware project root as argument (C/C++ compiler required).
P="$(cd "${1:?firmware project root required}" && pwd)"
H="$(cd "$(dirname "$0")" && pwd)"
B="$(mktemp -d)"
trap 'rm -rf "$B"' EXIT
E="$P/src/plc_native"
gcc -std=c11 -DLYNRA_PLC_MAX_INSTANCES=1 -I "$E" -c "$E/lynra_PLC_engine.c" -o "$B/engine.o"
gcc -std=c11 -I "$E" -c "$E/lynra_rtc_conditions.c" -o "$B/rtc.o"
g++ -std=c++11 -DLYNRA_PLC_MAX_INSTANCES=1 -I "$H/mock" -I "$P/include" -I "$P/src" "$P/src/plc_manager.cpp" "$H/test_manager.cpp" "$B/engine.o" "$B/rtc.o" -lm -o "$B/test"
"$B/test"
