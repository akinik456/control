#pragma once
#include <stdint.h>
#include "plc_native/lynra_rtc_conditions.h"
namespace RtcClockMath {
// Convert an already trusted UTC timestamp to local civil time without
// modifying the process timezone. Works past 2038 independently of time_t.
LynraRtcNow localFromUtc(int64_t utcSeconds, int32_t offsetMinutes, bool valid);
}
