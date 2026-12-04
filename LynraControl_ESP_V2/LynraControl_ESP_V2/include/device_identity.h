#pragma once
#include <Arduino.h>

bool DeviceIdentity_Init();
const String& DeviceIdentity_PairingCode();
bool DeviceIdentity_IsActivated();
// 16 raw unique-code bytes + 64 raw ECDSA signature bytes (R || S).
// Successful activation takes effect after reboot. Serialize callers.
bool DeviceIdentity_Activate(const uint8_t* record, size_t length);
