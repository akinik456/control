
#pragma once

#include <Arduino.h>
#include <vector>

#include "models/control_program.h"
#include "plc_native/lynra_PLC_engine.h"

bool plcConvertProgram(
    const ControlProgram &program,
    std::vector<LynraRule> &rules,
    std::vector<LynraRtcBinding> &rtcBindings,
    String &error);
