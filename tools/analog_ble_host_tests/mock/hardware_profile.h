#pragma once
#include <stdint.h>
namespace HardwareProfile {
extern uint32_t inputs,outputs;
inline bool init(){outputs=0;return true;}
inline uint32_t readInputs(){return inputs;}
inline uint32_t readOutputs(){return outputs;}
inline void writeOutputs(uint32_t v){outputs=v;}
}
