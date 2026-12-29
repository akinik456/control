#pragma once
#include <Arduino.h>

constexpr size_t kProductionRecordMax = 512;
struct ProductionIdentity {
    char model[65];
    char pcbId[33];
    char pcbRevision[17];
    uint32_t hardwareProfile;
    uint32_t productionTime;
    uint8_t di, dout, ai, ao, rs232, rs485, ble, wifi, rtc;
};
bool DeviceIdentity_Init();
const String& DeviceIdentity_PairingCode();
bool DeviceIdentity_IsActivated();
const ProductionIdentity& DeviceIdentity_Get();
// Complete signed record; successful activation takes effect after reboot.
// Serialize callers. No legacy production record support.
bool DeviceIdentity_Activate(const uint8_t* record, size_t length);

// 64 lowercase hex characters plus NUL; never export the production secret.
bool DeviceIdentity_CreateRegistrationProof(const char* authUid, char* dest, size_t capacity);
