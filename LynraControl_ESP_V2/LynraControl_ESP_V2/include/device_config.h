#pragma once
#include <stdint.h>

// Single source of truth for firmware version (decimal, 0..255).
#define LYNRA_FW_MAJOR 0
#define LYNRA_FW_MINOR 1
#define LYNRA_FW_PATCH 3
#define LYNRA_FW_STR_IMPL(x) #x
#define LYNRA_FW_STR(x) LYNRA_FW_STR_IMPL(x)

namespace DeviceConfig {
struct IoSettings {
    uint32_t modbusInputMask;
    uint32_t modbusOutputMask;
    uint32_t cloudInputMask;
    uint32_t cloudOutputMask;
};
static_assert(sizeof(IoSettings) == 16, "IO settings size");
// Read/write under DeviceAccess guard; init runs before communication tasks.
bool readIoSettings(IoSettings &settings);
bool saveIoSettings(const IoSettings &settings);
bool validIoSettings(const IoSettings &settings);
bool init();
// Persistent commissioning STOP hold; only an explicit RUN clears it.
bool commissioningHold();
bool setCommissioningHold(bool enabled);
bool rs232EventsEnabled();
bool saveRs232Events(bool enabled);
extern const char* kModel;
bool configureHardware();
bool hardwareReady();
static_assert(LYNRA_FW_MAJOR >= 0 && LYNRA_FW_MAJOR <= 255 &&
              LYNRA_FW_MINOR >= 0 && LYNRA_FW_MINOR <= 255 &&
              LYNRA_FW_PATCH >= 0 && LYNRA_FW_PATCH <= 255,
              "Firmware version components must be in 0..255");
constexpr char kFirmwareVersion[] = LYNRA_FW_STR(LYNRA_FW_MAJOR) "."
    LYNRA_FW_STR(LYNRA_FW_MINOR) "." LYNRA_FW_STR(LYNRA_FW_PATCH);
constexpr uint32_t kFirmwareVersionCode =
    (uint32_t(LYNRA_FW_MAJOR) << 16) |
    (uint32_t(LYNRA_FW_MINOR) << 8) | uint32_t(LYNRA_FW_PATCH);
extern const char* kHardwareVersion;
constexpr char kSerialNumber[] = "UNASSIGNED";
// Current prototype I/O capabilities; must match PLC manager hardware.
extern uint8_t kInputCount;
extern uint8_t kOutputCount;
}

#undef LYNRA_FW_STR
#undef LYNRA_FW_STR_IMPL
