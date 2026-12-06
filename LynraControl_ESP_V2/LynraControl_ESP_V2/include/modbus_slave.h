#pragma once
#include <stdint.h>
struct ModbusSettings {
    uint32_t baud;
    uint8_t slaveId, parity, stopBits;
};
bool modbusSlaveInit();
// Caller holds DeviceAccess mutex (BLE configuration).
bool modbusReadSettings(ModbusSettings &settings);
bool modbusSetSettings(const ModbusSettings &settings);
