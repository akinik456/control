#pragma once
#include <stdint.h>
#include "plc_native/lynra_rtc_conditions.h"

namespace RtcService {
// Fixed-point degrees: 39000000 = 39 degrees. Offset in minutes east of UTC.
// Settings belong to the DEVICE, not individual programs.
struct Settings {
    int32_t utcOffsetMinutes;
    int32_t latitudeE6;
    int32_t longitudeE6;
    int32_t locationValid;
};
static_assert(sizeof(Settings) == 16, "RTC NVS settings format");
struct Snapshot {
    LynraRtcNow now;
    LynraRtcLocation location;
};
struct Status {
    Settings config;
    Snapshot clock;
    int64_t utcSeconds;
};
bool validSettings(const Settings &settings);
bool init();                 // main task, before restoring a PLC program
void poll();                 // main task, outside PLC mutex; no I2C in this stage
Snapshot snapshot();         // thread-safe, no allocation or peripheral I/O
Settings settings();
// Read coherent configuration and current system clock, without changing cache.
bool readStatus(Status &status);
// Writes serialized by DeviceAccess; caller requires STOP and no manual mode.
// Main poll publishes refreshed clock snapshots, even if BLE worker writes.
bool saveSettings(const Settings &settings);
bool utcSupported(int64_t utcSeconds);
bool setUtc(int64_t utcSeconds);
}
