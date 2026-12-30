#include "lynra_rtc_conditions.h"
#include <math.h>
#include <stddef.h>

#define DAY_SECONDS 86400
#define MAX_OFFSET 35999
#define PI 3.14159265358979323846

static bool leap(unsigned y) {
    return y % 4u == 0u && (y % 100u != 0u || y % 400u == 0u);
}

static unsigned month_days(unsigned y, unsigned m) {
    static const uint8_t days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (m < 1u || m > 12u) return 0;
    return days[m-1u] + (m == 2u && leap(y) ? 1u : 0u);
}

/* Internal margin for overnight intervals spanning a year boundary. */
static bool date_valid(LynraRtcDate d) {
    return d.year >= 1999 && d.year <= 2100 &&
        d.month >= 1 && d.month <= 12 && d.day >= 1 &&
        d.day <= month_days(d.year, d.month);
}

static bool user_date_valid(LynraRtcDate d) {
    return d.year >= 2000 && d.year <= 2099 && date_valid(d);
}

static bool now_valid(const LynraRtcNow *n) {
    return n && n->valid && user_date_valid(n->date) &&
        n->second_of_day < DAY_SECONDS;
}

static int32_t day_number(LynraRtcDate d) {
    int32_t y = d.year - 1;
    int32_t n = y * 365 + y / 4 - y / 100 + y / 400;
    for (unsigned m = 1; m < d.month; ++m) n += (int32_t)month_days(d.year, m);
    return n + d.day - 1;
}

static LynraRtcDate shift_day(LynraRtcDate d, int days) {
    while (days > 0) {
        if (++d.day > month_days(d.year, d.month)) {
            d.day = 1;
            if (++d.month > 12) { d.month = 1; ++d.year; }
        }
        --days;
    }
    while (days < 0) {
        if (d.day > 1) --d.day;
        else {
            if (d.month > 1) --d.month;
            else { d.month = 12; --d.year; }
            d.day = (uint8_t)month_days(d.year, d.month);
        }
        ++days;
    }
    return d;
}

int lynra_rtc_weekday(LynraRtcDate d) {
    return date_valid(d) ? (int)(day_number(d) % 7) : -1;
}

static bool mask_valid(uint8_t mask) {
    return mask != 0 && (mask & 0x80u) == 0;
}

static bool day_enabled(uint8_t mask, LynraRtcDate d) {
    int dow = lynra_rtc_weekday(d);
    return dow >= 0 && (mask & (1u << dow)) != 0;
}

LynraRtcResult lynra_rtc_weekly(const LynraRtcWeekly *c, const LynraRtcNow *n) {
    if (!c || !mask_valid(c->weekdays) || c->start_second >= DAY_SECONDS ||
        c->end_second > DAY_SECONDS || c->start_second == c->end_second)
        return LYNRA_RTC_BAD_CONFIG;
    if (!now_valid(n)) return LYNRA_RTC_UNKNOWN;
    uint32_t time = n->second_of_day;
    if (c->start_second < c->end_second)
        return day_enabled(c->weekdays,n->date) && time >= c->start_second &&
            time < c->end_second ? LYNRA_RTC_TRUE : LYNRA_RTC_FALSE;

    /* The selected weekday belongs to the START of an overnight window. */
    bool active = (day_enabled(c->weekdays,n->date) && time >= c->start_second) ||
        (day_enabled(c->weekdays,shift_day(n->date,-1)) && time < c->end_second);
    return active ? LYNRA_RTC_TRUE : LYNRA_RTC_FALSE;
}

static LynraRtcDate clamp_date(unsigned year, unsigned month, unsigned day) {
    unsigned max_day = month_days(year,month);
    LynraRtcDate d = {(uint16_t)year, (uint8_t)month,
        (uint8_t)(day > max_day ? max_day : day)};
    return d;
}

static void next_month(unsigned *year, unsigned *month) {
    if (++*month > 12) { *month = 1; ++*year; }
}
static void prev_month(unsigned *year, unsigned *month) {
    if (*month > 1) --*month;
    else { *month = 12; --*year; }
}
static bool in_range(LynraRtcDate now, LynraRtcDate start, LynraRtcDate end) {
    int32_t v = day_number(now);
    return v >= day_number(start) && v <= day_number(end);
}

LynraRtcResult lynra_rtc_calendar(const LynraRtcCalendar *c, const LynraRtcNow *n) {
    if (!c) return LYNRA_RTC_BAD_CONFIG;
    switch (c->mode) {
    case LYNRA_RTC_CAL_ONCE:
        if (!user_date_valid(c->start) || !user_date_valid(c->end) ||
            day_number(c->start) > day_number(c->end)) return LYNRA_RTC_BAD_CONFIG;
        break;
    case LYNRA_RTC_CAL_MONTHLY:
        if (c->start.day < 1 || c->start.day > 31 ||
            c->end.day < 1 || c->end.day > 31) return LYNRA_RTC_BAD_CONFIG;
        break;
    case LYNRA_RTC_CAL_YEARLY:
        if (c->start.day < 1 || c->start.day > month_days(2000,c->start.month) ||
            c->end.day < 1 || c->end.day > month_days(2000,c->end.month))
            return LYNRA_RTC_BAD_CONFIG;
        break;
    default: return LYNRA_RTC_BAD_CONFIG;
    }
    if (!now_valid(n)) return LYNRA_RTC_UNKNOWN;
    if (c->mode == LYNRA_RTC_CAL_ONCE)
        return in_range(n->date,c->start,c->end) ? LYNRA_RTC_TRUE : LYNRA_RTC_FALSE;

    /* Inspect periods anchored in this and the previous month/year. */
    unsigned year = n->date.year, month = n->date.month;
    for (int i = 0; i < 2; ++i) {
        LynraRtcDate start, end;
        if (c->mode == LYNRA_RTC_CAL_MONTHLY) {
            unsigned ey = year, em = month;
            if (c->end.day < c->start.day) next_month(&ey,&em);
            start = clamp_date(year,month,c->start.day);
            end = clamp_date(ey,em,c->end.day);
            prev_month(&year,&month);
        } else {
            bool wrap = c->end.month * 32u + c->end.day <
                c->start.month * 32u + c->start.day;
            start = clamp_date(year,c->start.month,c->start.day);
            end = clamp_date(year + (wrap ? 1u : 0u),c->end.month,c->end.day);
            --year;
        }
        if (in_range(n->date,start,end)) return LYNRA_RTC_TRUE;
    }
    return LYNRA_RTC_FALSE;
}

static bool endpoint_valid(LynraRtcEndpoint e, bool is_end) {
    if (e.reference == LYNRA_RTC_FIXED)
        return e.seconds >= 0 && e.seconds <= DAY_SECONDS - (is_end ? 0 : 1);
    return (e.reference == LYNRA_RTC_SUNRISE || e.reference == LYNRA_RTC_SUNSET) &&
        e.seconds >= -MAX_OFFSET && e.seconds <= MAX_OFFSET;
}

static bool resolve_endpoint(LynraRtcEndpoint e, LynraRtcDate day,
    LynraRtcSolarProvider provider, void *context, int32_t *seconds) {
    if (e.reference == LYNRA_RTC_FIXED) { *seconds = e.seconds; return true; }
    LynraRtcSolarTimes t;
    if (!provider || provider(context,day,&t) != LYNRA_RTC_TRUE ||
        t.sunrise_second < 0 || t.sunrise_second >= DAY_SECONDS ||
        t.sunset_second < 0 || t.sunset_second >= DAY_SECONDS ||
        t.sunrise_second >= t.sunset_second) return false;
    *seconds = (e.reference == LYNRA_RTC_SUNRISE ? t.sunrise_second :
        t.sunset_second) + e.seconds;
    return true;
}

LynraRtcResult lynra_rtc_astronomical(const LynraRtcAstronomical *c,
    const LynraRtcNow *n, LynraRtcSolarProvider provider, void *context) {
    if (!c || !mask_valid(c->weekdays) || !endpoint_valid(c->start,false) ||
        !endpoint_valid(c->end,true) ||
        (c->start.reference == c->end.reference && c->start.seconds == c->end.seconds))
        return LYNRA_RTC_BAD_CONFIG;
    if (!now_valid(n)) return LYNRA_RTC_UNKNOWN;

    /* A solar offset may move an endpoint across midnight. Day selection
       belongs to the anchor date, not to the date shifted by the offset.
       With offsets under 10h and at most one overnight rollover, anchors
       -2..+1 are sufficient. All comparisons use a signed relative axis. */
    bool uncertain = false;
    for (int i = -2; i <= 1; ++i) {
        LynraRtcDate anchor = shift_day(n->date,i);
        if (!day_enabled(c->weekdays,anchor)) continue;
        int32_t start, end;
        if (!resolve_endpoint(c->start,anchor,provider,context,&start) ||
            !resolve_endpoint(c->end,anchor,provider,context,&end)) {
            uncertain = true;
            continue;
        }
        if (end == start) continue; /* coincident dynamic times: empty */
        if (end < start) {
            if (!resolve_endpoint(c->end,shift_day(anchor,1),provider,context,&end)) {
                uncertain = true;
                continue;
            }
            end += DAY_SECONDS;
            if (end <= start) { uncertain = true; continue; }
        }
        start += i * DAY_SECONDS;
        end += i * DAY_SECONDS;
        if ((int32_t)n->second_of_day >= start &&
            (int32_t)n->second_of_day < end) return LYNRA_RTC_TRUE;
    }
    return uncertain ? LYNRA_RTC_UNKNOWN : LYNRA_RTC_FALSE;
}

LynraRtcResult lynra_rtc_solar_times(const LynraRtcLocation *loc,
    LynraRtcDate date, LynraRtcSolarTimes *out) {
    if (!out) return LYNRA_RTC_BAD_CONFIG;
    out->sunrise_second = out->sunset_second = -1;
    if (!date_valid(date)) return LYNRA_RTC_BAD_CONFIG;
    if (!loc || !loc->valid) return LYNRA_RTC_UNKNOWN;
    if (!isfinite(loc->latitude_deg) || !isfinite(loc->longitude_deg) ||
        loc->latitude_deg < -90 || loc->latitude_deg > 90 ||
        loc->longitude_deg < -180 || loc->longitude_deg > 180 ||
        loc->utc_offset_minutes < -840 || loc->utc_offset_minutes > 840)
        return LYNRA_RTC_BAD_CONFIG;

    /* NOAA GML General Solar Position Calculations, harmonic approximation
       evaluated at local noon. This is an approximate geometric calculation,
       not a measurement. Use daily caching in the eventual integration. */
    LynraRtcDate jan1 = {date.year,1,1};
    const double gamma = (2.0 * PI / (leap(date.year) ? 366.0 : 365.0)) *
        (day_number(date) - day_number(jan1));
    const double equation = 229.18 * (0.000075 + 0.001868*cos(gamma)
        - 0.032077*sin(gamma) - 0.014615*cos(2*gamma) - 0.040849*sin(2*gamma));
    const double decl = 0.006918 - 0.399912*cos(gamma) + 0.070257*sin(gamma)
        - 0.006758*cos(2*gamma) + 0.000907*sin(2*gamma)
        - 0.002697*cos(3*gamma) + 0.00148*sin(3*gamma);
    const double lat = loc->latitude_deg * PI / 180.0;
    const double denom = cos(lat)*cos(decl);
    if (fabs(denom) < 1e-12) return LYNRA_RTC_UNKNOWN;
    const double arg = (cos(90.833 * PI / 180.0) - sin(lat)*sin(decl))/denom;
    if (!isfinite(arg) || arg <= -1.0 || arg >= 1.0) return LYNRA_RTC_UNKNOWN;
    const double hour_angle = acos(arg) * 180.0 / PI;
    const double noon = 720.0 - 4.0*loc->longitude_deg - equation +
        loc->utc_offset_minutes;
    const double rise = (noon - 4.0*hour_angle) * 60.0;
    const double set = (noon + 4.0*hour_angle) * 60.0;
    if (rise < 0.0 || set >= DAY_SECONDS || rise >= set) return LYNRA_RTC_UNKNOWN;
    const int32_t r = (int32_t)lround(rise), s = (int32_t)lround(set);
    if (r < 0 || s >= DAY_SECONDS || r >= s) return LYNRA_RTC_UNKNOWN;
    out->sunrise_second = r;
    out->sunset_second = s;
    return LYNRA_RTC_TRUE;
}

LynraRtcResult lynra_rtc_solar_provider(void *context, LynraRtcDate date,
    LynraRtcSolarTimes *out) {
    return lynra_rtc_solar_times((const LynraRtcLocation *)context,date,out);
}
