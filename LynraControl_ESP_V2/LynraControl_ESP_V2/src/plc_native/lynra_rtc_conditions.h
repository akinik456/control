#ifndef LYNRA_RTC_CONDITIONS_H
#define LYNRA_RTC_CONDITIONS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * RTC condition library, independent of PLC engine and hardware.
 * All date/time inputs are LOCAL civil time, 2000..2099.
 * Weekday mask: bit 0 Monday ... bit 6 Sunday.
 * UNKNOWN is NOT boolean false: caller must handle validity separately.
 */
typedef enum {
    LYNRA_RTC_UNKNOWN = -2,
    LYNRA_RTC_BAD_CONFIG = -1,
    LYNRA_RTC_FALSE = 0,
    LYNRA_RTC_TRUE = 1
} LynraRtcResult;

typedef struct {
    uint16_t year;
    uint8_t month, day;
} LynraRtcDate;

typedef struct {
    LynraRtcDate date;
    uint32_t second_of_day; /* 0..86399 */
    bool valid;            /* RTC has been initialized and is trustworthy */
} LynraRtcNow;

typedef struct {
    uint8_t weekdays;
    uint32_t start_second; /* 0..86399 */
    uint32_t end_second;   /* 0..86400; 86400 means next midnight */
} LynraRtcWeekly;

typedef enum {
    LYNRA_RTC_CAL_ONCE = 0,
    LYNRA_RTC_CAL_MONTHLY = 1,
    LYNRA_RTC_CAL_YEARLY = 2
} LynraRtcCalendarMode;

/*
 * Start and end dates are inclusive. ONCE: full date.
 * MONTHLY: day only. YEARLY: month/day only.
 * Short months clamp to their last valid day (including leap years).
 */
typedef struct {
    LynraRtcCalendarMode mode;
    LynraRtcDate start, end;
} LynraRtcCalendar;

typedef enum {
    LYNRA_RTC_FIXED = 0,
    LYNRA_RTC_SUNRISE = 1,
    LYNRA_RTC_SUNSET = 2
} LynraRtcReference;

typedef struct {
    LynraRtcReference reference;
    int32_t seconds; /* FIXED: seconds of day; solar: signed offset +/-35999 */
} LynraRtcEndpoint;

typedef struct {
    uint8_t weekdays;
    LynraRtcEndpoint start, end;
} LynraRtcAstronomical;

typedef struct {
    double latitude_deg;
    double longitude_deg;        /* east positive */
    int16_t utc_offset_minutes;  /* east positive, fixed offset in step 1 */
    bool valid;
} LynraRtcLocation;

typedef struct {
    int32_t sunrise_second, sunset_second; /* local seconds of day */
} LynraRtcSolarTimes;

/* Optional cached solar provider; return TRUE on success, UNKNOWN if no event.
 * Its date may be just outside 2000..2099 for boundary lookups. */
typedef LynraRtcResult (*LynraRtcSolarProvider)(
    void *context, LynraRtcDate date, LynraRtcSolarTimes *out);

LynraRtcResult lynra_rtc_weekly(const LynraRtcWeekly *config, const LynraRtcNow *now);
LynraRtcResult lynra_rtc_calendar(const LynraRtcCalendar *config, const LynraRtcNow *now);
LynraRtcResult lynra_rtc_astronomical(const LynraRtcAstronomical *config,
    const LynraRtcNow *now, LynraRtcSolarProvider solar, void *context);

/* Original implementation of approximate NOAA harmonic solar equations.
 * No network access. Polar/no-event or incompatible local date -> UNKNOWN. */
LynraRtcResult lynra_rtc_solar_times(const LynraRtcLocation *location,
    LynraRtcDate date, LynraRtcSolarTimes *out);
LynraRtcResult lynra_rtc_solar_provider(void *context,
    LynraRtcDate date, LynraRtcSolarTimes *out);

/* Monday=0 .. Sunday=6, or -1 for invalid date. */
int lynra_rtc_weekday(LynraRtcDate date);

#ifdef __cplusplus
}
#endif
#endif
