#pragma once
#include "plc_manager.h"

// Cloud-facing copy, independent of BLE commissioning state and user injection.
inline PlcAnalogSnapshot cloudAnalogSnapshot(const PlcAnalogSnapshot &input,
                                              bool readOK, uint8_t liveState) {
    PlcAnalogSnapshot result{};
    if (!readOK) return result;
    result.hardwareReady = input.hardwareReady;
    if (!input.configured) return result;
    result.configured = true;
    result.type = input.type;
    result.decimals = input.decimals;
    result.minimum = input.minimum;
    result.maximum = input.maximum;
    for (unsigned i=0; i<sizeof(result.unit); ++i) result.unit[i]=input.unit[i];
    result.unit[sizeof(result.unit)-1]=0;
    // Test samples must never appear as real raw or engineering measurements.
    if (input.hardwareReady && !input.test && (liveState == 0 || liveState == 2)) {
        result.present = input.present;
        result.valid = input.present && input.valid;
        result.raw = result.present ? input.raw : 0;
        result.scaled = result.valid ? input.scaled : 0;
    }
    return result;
}
