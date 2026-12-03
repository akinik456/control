#pragma once
#include <stddef.h>
#include <stdint.h>

// LittleFS must already be mounted. No automatic formatting.
namespace PlcProgramStore {
constexpr size_t kMaxProgramSize = 32768;
bool begin();
bool prepare(const uint8_t* data, size_t length);
bool commit();
bool load(uint8_t* destination, size_t capacity, size_t& length);
bool hasProgram();
bool programSize(size_t& length);
// Caller serializes access with DeviceAccess mutex.
struct Snapshot { uint32_t generation; size_t length; uint8_t slot; };
bool openSnapshot(Snapshot& snapshot);
bool readSnapshot(const Snapshot& snapshot, size_t offset, uint8_t* dest, size_t count);
}
