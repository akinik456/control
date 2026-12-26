#pragma once
#include <stdint.h>

namespace DisplayBle {
constexpr uint8_t ReadInfo = 0x90, InfoReply = 0x91;
constexpr uint8_t ReadData = 0x92, DataReply = 0x93;
constexpr uint8_t WriteBegin = 0x94, WriteData = 0x96, WriteEnd = 0x98;
constexpr uint8_t WriteReply = 0x9A, WriteCancel = 0x9C;
constexpr uint8_t MaxChunk = 192;
enum class Status : uint8_t {
    Ok = 0, Invalid = 1, Busy = 2, NoSession = 3, Conflict = 4,
    Offset = 5, Crc = 6, Storage = 7
};
using Send = void (*)(uint8_t, uint32_t, const uint8_t *, uint16_t);
bool isCommand(uint8_t type);
// All invocations serialized by DeviceAccess (BLE worker / bleLoop).
void handle(uint8_t cmd, uint32_t seq, const uint8_t *payload, uint16_t len,
            uint32_t nowMs, bool allowed, Send send);
void expire(uint32_t nowMs);
void reset();
}
