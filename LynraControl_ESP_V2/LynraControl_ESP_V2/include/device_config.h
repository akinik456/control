#pragma once
#include <stdint.h>

// Single source of truth for firmware version (decimal, 0..255).
#define LYNRA_FW_MAJOR 0
#define LYNRA_FW_MINOR 2
#define LYNRA_FW_PATCH 0
#define LYNRA_FW_STR_IMPL(x) #x
#define LYNRA_FW_STR(x) LYNRA_FW_STR_IMPL(x)

namespace DeviceConfig {
bool init();
bool rs232EventsEnabled();
bool saveRs232Events(bool enabled);
constexpr char kModel[] = "LC-44";
static_assert(LYNRA_FW_MAJOR >= 0 && LYNRA_FW_MAJOR <= 255 &&
              LYNRA_FW_MINOR >= 0 && LYNRA_FW_MINOR <= 255 &&
              LYNRA_FW_PATCH >= 0 && LYNRA_FW_PATCH <= 255,
              "Firmware version components must be in 0..255");
constexpr char kFirmwareVersion[] = LYNRA_FW_STR(LYNRA_FW_MAJOR) "."
    LYNRA_FW_STR(LYNRA_FW_MINOR) "." LYNRA_FW_STR(LYNRA_FW_PATCH);
constexpr uint32_t kFirmwareVersionCode =
    (uint32_t(LYNRA_FW_MAJOR) << 16) |
    (uint32_t(LYNRA_FW_MINOR) << 8) | uint32_t(LYNRA_FW_PATCH);
constexpr char kHardwareVersion[] = "PROTO";
constexpr char kSerialNumber[] = "UNASSIGNED";
// Current prototype I/O capabilities; must match PLC manager hardware.
constexpr uint8_t kInputCount = 4;
constexpr uint8_t kOutputCount = 4;
}

#undef LYNRA_FW_STR
#undef LYNRA_FW_STR_IMPL
