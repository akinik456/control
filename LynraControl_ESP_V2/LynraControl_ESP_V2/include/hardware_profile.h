#pragma once
#include <Arduino.h>
#include "sdkconfig.h"
#include "board_pins.h"

// Profile IDs identify electrical interfaces, not product or PCB revisions.
namespace HardwareProfile {
struct Descriptor {
    uint32_t id;
    uint8_t di, dout, ai, ao;
    bool (*begin)();
    uint32_t (*readInputs)();
    uint32_t (*readOutputs)();
    void (*writeOutputs)(uint32_t);
};
namespace Direct44 {
#if defined(CONFIG_IDF_TARGET_ESP32)
constexpr uint32_t id = 1;
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
constexpr uint32_t id = 2;
#else
#error Unsupported hardware target
#endif
using BoardPins::inputs;
using BoardPins::outputs;
inline bool begin() {
    for (uint8_t pin : outputs) { digitalWrite(pin, LOW); pinMode(pin, OUTPUT); }
#if defined(CONFIG_IDF_TARGET_ESP32)
    // GPIO34/35/36/39 are input-only with no internal pull resistors.
    for (uint8_t pin : inputs) pinMode(pin, INPUT);
#else
    for (uint8_t pin : inputs) pinMode(pin, INPUT_PULLDOWN);
#endif
    return true;
}
inline uint32_t readInputs() {
    uint32_t mask=0;
    for (unsigned i=0;i<sizeof(inputs);++i) if(digitalRead(inputs[i])==HIGH) mask|=uint32_t(1)<<i;
    return mask;
}
inline uint32_t readOutputs() {
    uint32_t mask=0;
    for (unsigned i=0;i<sizeof(outputs);++i) if(digitalRead(outputs[i])==HIGH) mask|=uint32_t(1)<<i;
    return mask;
}
inline void writeOutputs(uint32_t mask) {
    for (unsigned i=0;i<sizeof(outputs);++i) digitalWrite(outputs[i], (mask & (uint32_t(1)<<i)) ? HIGH : LOW);
}
constexpr Descriptor descriptor{ id, 4,4,0,0,begin,readInputs,readOutputs,writeOutputs };
}
inline const Descriptor* find(uint32_t id) {
    return id==Direct44::id ? &Direct44::descriptor : nullptr;
}
// Selected once at boot, before communication tasks start.
inline const Descriptor*& selected() { static const Descriptor* p = nullptr; return p; }
inline bool select(uint32_t id, uint8_t di, uint8_t dout, uint8_t ai, uint8_t ao) {
    const auto* p = find(id);
    selected() = (p && p->di == di && p->dout == dout && p->ai == ai && p->ao == ao) ? p : nullptr;
    return selected() != nullptr;
}
inline bool init() { return selected() ? selected()->begin() : true; }
inline uint32_t readInputs() { return selected() ? selected()->readInputs() : 0; }
inline uint32_t readOutputs() { return selected() ? selected()->readOutputs() : 0; }
inline void writeOutputs(uint32_t mask) { if (selected()) selected()->writeOutputs(mask); }
}
