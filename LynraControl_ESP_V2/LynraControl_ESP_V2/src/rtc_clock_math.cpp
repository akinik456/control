#include "rtc_clock_math.h"
namespace RtcClockMath {
LynraRtcNow localFromUtc(int64_t utc, int32_t offset, bool valid) {
    LynraRtcNow result{};
    // UTC margin for local time near 2000-01-01 / 2100-01-01.
    // Bound BEFORE addition so overflow is impossible even for corrupt inputs.
    if (!valid || offset < -840 || offset > 840 ||
        utc < INT64_C(946598400) || utc >= INT64_C(4102531200)) return result;
    const int64_t local = utc + int64_t(offset) * 60;
    if (local < INT64_C(946684800) || local >= INT64_C(4102444800)) return result;
    uint32_t days = uint32_t((local - INT64_C(946684800)) / 86400);
    unsigned year = 2000;
    auto leap = [](unsigned y) { return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0); };
    while (days >= (leap(year) ? 366u : 365u)) { days -= leap(year) ? 366u : 365u; ++year; }
    static const unsigned lengths[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    unsigned month = 1;
    while (month <= 12) {
        const unsigned n = lengths[month-1] + (month == 2 && leap(year) ? 1u : 0u);
        if (days < n) break;
        days -= n;
        ++month;
    }
    result.date.year = uint16_t(year);
    result.date.month = uint8_t(month);
    result.date.day = uint8_t(days+1);
    result.second_of_day = uint32_t(local % 86400);
    result.valid = true;
    return result;
}
}
