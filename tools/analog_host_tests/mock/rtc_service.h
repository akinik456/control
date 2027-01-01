#pragma once
#include "plc_native/lynra_PLC_engine.h"
namespace RtcService {
struct Snapshot { LynraRtcNow now; LynraRtcLocation location; };
inline Snapshot snapshot(){return {};}
}
