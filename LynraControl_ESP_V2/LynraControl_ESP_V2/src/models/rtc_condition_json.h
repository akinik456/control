#pragma once
#include <ArduinoJson.h>
#include "plc_native/lynra_PLC_engine.h"
// Strict version-3 RTC condition decoder. Configuration fields are integer,
// range-checked before narrowing. Does not touch the destination on failure.
bool readRtcCondition(JsonVariantConst json, LynraRtcBinding &binding);
bool validRtcBinding(const LynraRtcBinding &binding);
