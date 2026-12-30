#pragma once
#include <stdint.h>
namespace RtcBle {
using Reply = void (*)(uint8_t type, uint32_t seq, const uint8_t *payload, uint16_t length);
bool isCommand(uint8_t type);
// Call under DeviceAccess lock. Read requires hardware/idle access;
// writes additionally require STOP and no manual control.
void handle(uint8_t type, uint32_t seq, const uint8_t *payload, uint16_t length,
            bool readAllowed, bool writeAllowed, Reply reply);
}
