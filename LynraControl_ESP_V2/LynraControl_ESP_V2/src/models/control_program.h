
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <vector>

#include "control_block.h"

// Only A1 is supported by this firmware preparation.
struct AnalogInputConfig {
    bool configured = false;
    uint8_t type = LYNRA_ANALOG_4_20MA;
    int64_t engineeringMin = 0;
    int64_t engineeringMax = 100 * LYNRA_ANALOG_SCALE;
    uint8_t decimals = 1;
    String unit;
    bool valid() const {
        return configured && type <= LYNRA_ANALOG_4_20MA && decimals <= 6 &&
               engineeringMin >= -LYNRA_ANALOG_LIMIT && engineeringMin <= LYNRA_ANALOG_LIMIT &&
               engineeringMax >= -LYNRA_ANALOG_LIMIT && engineeringMax <= LYNRA_ANALOG_LIMIT &&
               engineeringMin != engineeringMax;
    }
};

// Flutter: models/control_program.dart
struct ControlProgram
{
    String name;
    std::vector<ControlBlock> controlBlocks;
    int formatVersion = 2; // v5 adds analog settings and conditions.
    AnalogInputConfig analogInput;
    bool fromJson(JsonVariantConst json);
    bool validate(String &error) const;
};


// Current Direct44 hardware profile. Engine address space is larger, but
// nonexistent physical pins must never become valid through the JSON layer.
namespace ProgramSignal {
inline bool marker(int64_t id) {
    return id >= LYNRA_PLC_MARKER(1) && id <= LYNRA_PLC_MARKER(32);
}
inline bool source(int version, int64_t id, bool optional = false) {
    return (optional && id == 0) || (id >= 1 && id <= 4) ||
        (version >= 4 && ((id >= LYNRA_PLC_SOURCE_Q(1) &&
                           id <= LYNRA_PLC_SOURCE_Q(4)) || marker(id)));
}
inline bool target(int version, int64_t id) {
    return (id >= 1 && id <= 4) || (version >= 4 && marker(id));
}
}
