#include "rtc_condition_json.h"
#include <string.h>

namespace {
bool integer(JsonVariantConst v, int32_t lo, int32_t hi, int32_t &out) {
    if (!v.is<int32_t>()) return false;
    const int32_t n = v.as<int32_t>();
    if (n < lo || n > hi) return false;
    out = n;
    return true;
}
bool date(JsonVariantConst v, LynraRtcCalendarMode mode, LynraRtcDate &out) {
    if (!v.is<JsonObjectConst>()) return false;
    int32_t year = 0, month = 0, day = 0;
    if (mode == LYNRA_RTC_CAL_ONCE && !integer(v["year"], 2000, 2099, year)) return false;
    if (mode != LYNRA_RTC_CAL_MONTHLY && !integer(v["month"], 1, 12, month)) return false;
    if (!integer(v["day"], 1, 31, day)) return false;
    out = {uint16_t(year), uint8_t(month), uint8_t(day)};
    return true;
}
bool endpoint(JsonVariantConst v, bool end, LynraRtcEndpoint &out) {
    if (!v.is<JsonObjectConst>() || !v["reference"].is<const char*>()) return false;
    const char *name = v["reference"].as<const char*>();
    LynraRtcReference ref;
    if (!strcmp(name,"fixed")) ref = LYNRA_RTC_FIXED;
    else if (!strcmp(name,"sunrise")) ref = LYNRA_RTC_SUNRISE;
    else if (!strcmp(name,"sunset")) ref = LYNRA_RTC_SUNSET;
    else return false;
    int32_t value;
    if (!integer(v["seconds"], ref == LYNRA_RTC_FIXED ? 0 : -35999,
                  ref == LYNRA_RTC_FIXED ? (end ? 86400 : 86399) : 35999, value)) return false;
    out = {ref,value};
    return true;
}
}
bool validRtcBinding(const LynraRtcBinding &b) {
    LynraRtcResult r;
    switch (b.type) {
        case LYNRA_RTC_WEEKLY: r=lynra_rtc_weekly(&b.config.weekly,nullptr); break;
        case LYNRA_RTC_CALENDAR: r=lynra_rtc_calendar(&b.config.calendar,nullptr); break;
        case LYNRA_RTC_ASTRONOMICAL: r=lynra_rtc_astronomical(&b.config.astronomical,nullptr,nullptr,nullptr); break;
        default: return false;
    }
    return r == LYNRA_RTC_UNKNOWN;
}
bool readRtcCondition(JsonVariantConst json, LynraRtcBinding &binding) {
    if (!json.is<JsonObjectConst>() || !json["type"].is<const char*>()) return false;
    const char *type = json["type"].as<const char*>();
    LynraRtcBinding b{};
    int32_t days, start, end;
    if (!strcmp(type,"weekly")) {
        b.type = LYNRA_RTC_WEEKLY;
        if (!integer(json["weekdays"],1,127,days) ||
            !integer(json["startSecond"],0,86399,start) ||
            !integer(json["endSecond"],0,86400,end)) return false;
        b.config.weekly = {uint8_t(days),uint32_t(start),uint32_t(end)};
    } else if (!strcmp(type,"calendar")) {
        b.type = LYNRA_RTC_CALENDAR;
        if (!json["mode"].is<const char*>()) return false;
        const char *mode = json["mode"].as<const char*>();
        b.config.calendar = LynraRtcCalendar{};
        auto &c = b.config.calendar;
        if (!strcmp(mode,"once")) c.mode=LYNRA_RTC_CAL_ONCE;
        else if (!strcmp(mode,"monthly")) c.mode=LYNRA_RTC_CAL_MONTHLY;
        else if (!strcmp(mode,"yearly")) c.mode=LYNRA_RTC_CAL_YEARLY;
        else return false;
        if (!date(json["start"],c.mode,c.start) || !date(json["end"],c.mode,c.end)) return false;
    } else if (!strcmp(type,"astronomical")) {
        b.type = LYNRA_RTC_ASTRONOMICAL;
        b.config.astronomical = LynraRtcAstronomical{};
        auto &c = b.config.astronomical;
        if (!integer(json["weekdays"],1,127,days) ||
            !endpoint(json["start"],false,c.start) ||
            !endpoint(json["end"],true,c.end)) return false;
        c.weekdays=uint8_t(days);
    } else return false;
    if (!validRtcBinding(b)) return false;
    binding=b;
    return true;
}
