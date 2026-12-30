#include "rtc_ble.h"
#include "rtc_service.h"
#include <stdint.h>

namespace RtcBle {
namespace {
constexpr uint8_t GET=0xA0, SET_CONFIG=0xA2, SET_UTC=0xA4;
enum Status : uint8_t { Ok=0, Invalid=1, Busy=2, Failed=3, Range=4, Unavailable=5 };
uint32_t u32(const uint8_t *p) {
    uint32_t n=0; for (unsigned i=0;i<4;++i) n|=uint32_t(p[i])<<(8*i); return n;
}
int32_t i32(const uint8_t *p) {
    const uint32_t n=u32(p);
    return n<=INT32_MAX ? int32_t(n) : int32_t(int64_t(n)-INT64_C(4294967296));
}
uint64_t u64(const uint8_t *p) {
    uint64_t n=0; for (unsigned i=0;i<8;++i) n|=uint64_t(p[i])<<(8*i); return n;
}
void put32(uint8_t *p,uint32_t n) {
    for (unsigned i=0;i<4;++i) p[i]=uint8_t(n>>(8*i));
}
void put64(uint8_t *p,uint64_t n) {
    for (unsigned i=0;i<8;++i) p[i]=uint8_t(n>>(8*i));
}
void fail(uint8_t type,uint32_t seq,Status status,Reply reply) {
    const uint8_t p[]={uint8_t(status)};
    reply(uint8_t(type+1),seq,p,sizeof(p));
}
void replyStatus(uint8_t type,uint32_t seq,Reply reply) {
    RtcService::Status s{};
    if (!RtcService::readStatus(s)) { fail(type,seq,Unavailable,reply); return; }
    uint8_t p[44]={};
    p[0]=Ok; p[1]=1; p[2]=s.clock.now.valid?1:0;
    if (s.clock.now.valid) {
        put64(p+4,uint64_t(s.utcSeconds));
        p[12]=uint8_t(s.clock.now.date.year);
        p[13]=uint8_t(s.clock.now.date.year>>8);
        p[14]=s.clock.now.date.month; p[15]=s.clock.now.date.day;
        put32(p+16,s.clock.now.second_of_day);
    }
    put32(p+20,uint32_t(s.config.utcOffsetMinutes));
    put32(p+24,uint32_t(s.config.latitudeE6));
    put32(p+28,uint32_t(s.config.longitudeE6));
    put32(p+32,uint32_t(s.config.locationValid));
    LynraRtcSolarTimes solar{};
    if (s.clock.now.valid && s.clock.location.valid &&
        lynra_rtc_solar_times(&s.clock.location,s.clock.now.date,&solar)==LYNRA_RTC_TRUE) {
        p[3]=1;
        put32(p+36,uint32_t(solar.sunrise_second));
        put32(p+40,uint32_t(solar.sunset_second));
    }
    reply(uint8_t(type+1),seq,p,sizeof(p));
}
}
bool isCommand(uint8_t type) { return type==GET || type==SET_CONFIG || type==SET_UTC; }
void handle(uint8_t type,uint32_t seq,const uint8_t *payload,uint16_t length,
            bool readAllowed,bool writeAllowed,Reply reply) {
    if (!reply || !isCommand(type)) return;
    if (!readAllowed || (type!=GET && !writeAllowed)) { fail(type,seq,Busy,reply); return; }
    if (type==GET) {
        if (length!=0) { fail(type,seq,Invalid,reply); return; }
    } else if (type==SET_CONFIG) {
        if (!payload || length!=16) { fail(type,seq,Invalid,reply); return; }
        const RtcService::Settings s{i32(payload),i32(payload+4),i32(payload+8),i32(payload+12)};
        if (!RtcService::validSettings(s)) { fail(type,seq,Range,reply); return; }
        if (!RtcService::saveSettings(s)) { fail(type,seq,Failed,reply); return; }
    } else {
        if (!payload || length!=8) { fail(type,seq,Invalid,reply); return; }
        const uint64_t utc=u64(payload);
        if (utc>INT64_MAX || !RtcService::utcSupported(int64_t(utc))) { fail(type,seq,Range,reply); return; }
        if (!RtcService::setUtc(int64_t(utc))) { fail(type,seq,Failed,reply); return; }
    }
    replyStatus(type,seq,reply);
}
}
