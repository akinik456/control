#include "lynra_rtc_conditions.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#define H(h,m) ((h)*3600+(m)*60)
#define MON (1u<<0)
#define ALL 127u

static unsigned checks;
#define CHECK(expr) do { ++checks; if (!(expr)) { \
  fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expr); return EXIT_FAILURE; \
} } while (0)

static LynraRtcNow at(unsigned y,unsigned m,unsigned d,unsigned h,unsigned min,unsigned sec) {
    LynraRtcNow n = {{(uint16_t)y,(uint8_t)m,(uint8_t)d},H(h,min)+sec,true};
    return n;
}

/* Deliberately make sunrise one minute later each day to detect the error
 * of using a start day's sunrise rather than the actual next day's sunrise. */
static LynraRtcResult fake_solar(void *unused,LynraRtcDate d,LynraRtcSolarTimes *t) {
    (void)unused;
    t->sunrise_second = (int32_t)(H(6,0)+d.day*60u);
    t->sunset_second = (int32_t)H(18,0);
    return LYNRA_RTC_TRUE;
}
static LynraRtcResult polar(void *unused,LynraRtcDate d,LynraRtcSolarTimes *t) {
    (void)unused; (void)d; (void)t; return LYNRA_RTC_UNKNOWN;
}

int main(void) {
    LynraRtcNow n = at(2026,12,28,8,0,0);
    CHECK(lynra_rtc_weekday(n.date)==0);
    CHECK(lynra_rtc_weekday((LynraRtcDate){2000,1,1})==5);
    CHECK(lynra_rtc_weekday((LynraRtcDate){2026,2,29})==-1);

    LynraRtcWeekly w={MON,H(8,0),H(18,0)};
    CHECK(lynra_rtc_weekly(&w,&n)==LYNRA_RTC_TRUE);
    n=at(2026,12,28,7,59,59); CHECK(lynra_rtc_weekly(&w,&n)==LYNRA_RTC_FALSE);
    n=at(2026,12,28,18,0,0); CHECK(lynra_rtc_weekly(&w,&n)==LYNRA_RTC_FALSE);
    n=at(2026,12,29,9,0,0); CHECK(lynra_rtc_weekly(&w,&n)==LYNRA_RTC_FALSE);
    w=(LynraRtcWeekly){MON,H(22,0),H(6,0)};
    n=at(2026,12,28,22,0,0); CHECK(lynra_rtc_weekly(&w,&n)==LYNRA_RTC_TRUE);
    n=at(2026,12,29,5,59,59); CHECK(lynra_rtc_weekly(&w,&n)==LYNRA_RTC_TRUE);
    n=at(2026,12,29,6,0,0); CHECK(lynra_rtc_weekly(&w,&n)==LYNRA_RTC_FALSE);
    n=at(2026,12,29,23,0,0); CHECK(lynra_rtc_weekly(&w,&n)==LYNRA_RTC_FALSE);
    w=(LynraRtcWeekly){ALL,0,86400};
    n=at(2026,12,29,23,59,59); CHECK(lynra_rtc_weekly(&w,&n)==LYNRA_RTC_TRUE);
    n.valid=false; CHECK(lynra_rtc_weekly(&w,&n)==LYNRA_RTC_UNKNOWN);
    w.end_second=0; CHECK(lynra_rtc_weekly(&w,&n)==LYNRA_RTC_BAD_CONFIG);
    w=(LynraRtcWeekly){0,0,86400}; CHECK(lynra_rtc_weekly(&w,&n)==LYNRA_RTC_BAD_CONFIG);

    LynraRtcCalendar cal={LYNRA_RTC_CAL_ONCE,{2026,12,30},{2027,1,2}};
    n=at(2026,12,29,23,59,59); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_FALSE);
    n=at(2026,12,30,0,0,0); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_TRUE);
    n=at(2027,1,2,23,59,59); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_TRUE);
    n=at(2027,1,3,0,0,0); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_FALSE);
    cal=(LynraRtcCalendar){LYNRA_RTC_CAL_YEARLY,{0,12,15},{0,1,7}};
    n=at(2026,1,7,23,59,59); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_TRUE);
    n=at(2026,1,8,0,0,0); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_FALSE);
    n=at(2026,12,14,23,59,59); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_FALSE);
    n=at(2026,12,15,0,0,0); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_TRUE);
    cal=(LynraRtcCalendar){LYNRA_RTC_CAL_YEARLY,{0,2,29},{0,2,29}};
    n=at(2028,2,29,12,0,0); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_TRUE);
    n=at(2027,2,28,12,0,0); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_TRUE);
    n=at(2027,2,27,23,59,59); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_FALSE);
    cal=(LynraRtcCalendar){LYNRA_RTC_CAL_MONTHLY,{0,0,28},{0,0,5}};
    n=at(2026,3,5,23,59,59); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_TRUE);
    n=at(2026,3,6,0,0,0); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_FALSE);
    cal=(LynraRtcCalendar){LYNRA_RTC_CAL_MONTHLY,{0,0,31},{0,0,31}};
    n=at(2026,2,28,12,0,0); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_TRUE);
    n=at(2028,2,29,12,0,0); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_TRUE);
    n=at(2028,2,28,12,0,0); CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_FALSE);
    cal=(LynraRtcCalendar){LYNRA_RTC_CAL_ONCE,{2026,2,29},{2026,3,1}};
    CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_BAD_CONFIG);
    cal=(LynraRtcCalendar){LYNRA_RTC_CAL_ONCE,{2026,1,1},{2026,12,31}};
    n.valid=false; CHECK(lynra_rtc_calendar(&cal,&n)==LYNRA_RTC_UNKNOWN);

    LynraRtcAstronomical a={MON,{LYNRA_RTC_SUNSET,-900},{LYNRA_RTC_SUNRISE,600}};
    n=at(2026,12,28,17,44,59); CHECK(lynra_rtc_astronomical(&a,&n,fake_solar,NULL)==LYNRA_RTC_FALSE);
    n=at(2026,12,28,17,45,0); CHECK(lynra_rtc_astronomical(&a,&n,fake_solar,NULL)==LYNRA_RTC_TRUE);
    n=at(2026,12,29,6,38,59); CHECK(lynra_rtc_astronomical(&a,&n,fake_solar,NULL)==LYNRA_RTC_TRUE);
    n=at(2026,12,29,6,39,0); CHECK(lynra_rtc_astronomical(&a,&n,fake_solar,NULL)==LYNRA_RTC_FALSE);
    n=at(2026,12,29,18,0,0); CHECK(lynra_rtc_astronomical(&a,&n,fake_solar,NULL)==LYNRA_RTC_FALSE);
    a=(LynraRtcAstronomical){MON,{LYNRA_RTC_SUNSET,-900},{LYNRA_RTC_FIXED,H(23,30)}};
    n=at(2026,12,28,23,29,59); CHECK(lynra_rtc_astronomical(&a,&n,fake_solar,NULL)==LYNRA_RTC_TRUE);
    n=at(2026,12,28,23,30,0); CHECK(lynra_rtc_astronomical(&a,&n,fake_solar,NULL)==LYNRA_RTC_FALSE);
    a=(LynraRtcAstronomical){MON,{LYNRA_RTC_SUNRISE,-(int32_t)H(8,0)},{LYNRA_RTC_SUNRISE,0}};
    n=at(2026,12,27,22,27,59); CHECK(lynra_rtc_astronomical(&a,&n,fake_solar,NULL)==LYNRA_RTC_FALSE);
    n=at(2026,12,27,22,28,0); CHECK(lynra_rtc_astronomical(&a,&n,fake_solar,NULL)==LYNRA_RTC_TRUE);
    a=(LynraRtcAstronomical){MON,{LYNRA_RTC_SUNSET,25200},{LYNRA_RTC_SUNSET,28800}};
    n=at(2026,12,29,1,30,0); CHECK(lynra_rtc_astronomical(&a,&n,fake_solar,NULL)==LYNRA_RTC_TRUE);
    n=at(2026,12,29,2,0,0); CHECK(lynra_rtc_astronomical(&a,&n,fake_solar,NULL)==LYNRA_RTC_FALSE);
    CHECK(lynra_rtc_astronomical(&a,&n,polar,NULL)==LYNRA_RTC_UNKNOWN);
    a=(LynraRtcAstronomical){MON,{LYNRA_RTC_FIXED,H(8,0)},{LYNRA_RTC_FIXED,H(18,0)}};
    n=at(2026,12,28,12,0,0); CHECK(lynra_rtc_astronomical(&a,&n,NULL,NULL)==LYNRA_RTC_TRUE);
    a.end.seconds=a.start.seconds; CHECK(lynra_rtc_astronomical(&a,&n,NULL,NULL)==LYNRA_RTC_BAD_CONFIG);
    a.end=(LynraRtcEndpoint){LYNRA_RTC_SUNSET,36000}; CHECK(lynra_rtc_astronomical(&a,&n,NULL,NULL)==LYNRA_RTC_BAD_CONFIG);
    a.end=(LynraRtcEndpoint){LYNRA_RTC_SUNSET,0}; n.valid=false;
    CHECK(lynra_rtc_astronomical(&a,&n,fake_solar,NULL)==LYNRA_RTC_UNKNOWN);

    LynraRtcLocation loc={39.93,32.86,180,true};
    LynraRtcSolarTimes summer,winter;
    CHECK(lynra_rtc_solar_times(&loc,(LynraRtcDate){2026,6,21},&summer)==LYNRA_RTC_TRUE);
    CHECK(lynra_rtc_solar_times(&loc,(LynraRtcDate){2026,12,21},&winter)==LYNRA_RTC_TRUE);
    /* Plausibility checks, not accuracy certification. */
    CHECK(summer.sunrise_second >= H(5,0) && summer.sunrise_second < H(5,45));
    CHECK(summer.sunset_second >= H(20,0) && summer.sunset_second < H(20,45));
    CHECK(winter.sunrise_second > H(7,45) && winter.sunrise_second < H(8,30));
    CHECK(winter.sunset_second > H(17,0) && winter.sunset_second < H(17,45));
    CHECK(summer.sunset_second - summer.sunrise_second > winter.sunset_second - winter.sunrise_second);
    loc.utc_offset_minutes=120;
    LynraRtcSolarTimes adjusted;
    CHECK(lynra_rtc_solar_times(&loc,(LynraRtcDate){2026,6,21},&adjusted)==LYNRA_RTC_TRUE);
    CHECK(summer.sunrise_second-adjusted.sunrise_second==3600);
    CHECK(summer.sunset_second-adjusted.sunset_second==3600);
    loc.latitude_deg=89.0;
    CHECK(lynra_rtc_solar_times(&loc,(LynraRtcDate){2026,6,21},&adjusted)==LYNRA_RTC_UNKNOWN);
    loc.latitude_deg=NAN; CHECK(lynra_rtc_solar_times(&loc,(LynraRtcDate){2026,6,21},&adjusted)==LYNRA_RTC_BAD_CONFIG);
    loc.valid=false; CHECK(lynra_rtc_solar_times(&loc,(LynraRtcDate){2026,6,21},&adjusted)==LYNRA_RTC_UNKNOWN);

    printf("PASS: %u RTC checks\n",checks);
    printf("Ankara example, approximate solar calculation, UTC+3\n");
    printf("2026-06-21 %02d:%02d / %02d:%02d\n", summer.sunrise_second/3600,
        summer.sunrise_second/60%60,summer.sunset_second/3600,summer.sunset_second/60%60);
    printf("2026-12-21 %02d:%02d / %02d:%02d\n", winter.sunrise_second/3600,
        winter.sunrise_second/60%60,winter.sunset_second/3600,winter.sunset_second/60%60);
    return EXIT_SUCCESS;
}
