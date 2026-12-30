#include "rtc_service.h"
#include "rtc_clock_math.h"
#include <Arduino.h>
#include <Preferences.h>
#include <time.h>
#include <sys/time.h>
#include <limits>
#include <string.h>
#include <freertos/FreeRTOS.h>

namespace RtcService {
namespace {
// Prototype default Turkey UTC+3; no assumed astronomical coordinates.
Settings config{180, 0, 0, 0};
Snapshot current{};
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
bool initialized = false;
uint32_t revision = 0;   // protected by mux
uint32_t lastRevision = UINT32_MAX; // main-task-only cache keys
int64_t lastUtc = INT64_MIN;
constexpr int64_t trustedEpoch = INT64_C(1767225600); // same as FirebaseTls_Prepare

Snapshot buildSnapshot(const Settings &s, int64_t utc) {
    Snapshot next{};
    next.now = RtcClockMath::localFromUtc(utc, s.utcOffsetMinutes, utc >= trustedEpoch);
    next.location.latitude_deg = s.latitudeE6 / 1000000.0;
    next.location.longitude_deg = s.longitudeE6 / 1000000.0;
    next.location.utc_offset_minutes = int16_t(s.utcOffsetMinutes);
    next.location.valid = s.locationValid != 0;
    return next;
}
void refresh(bool logChange) {
    portENTER_CRITICAL(&mux);
    const Settings s = config;
    const uint32_t version = revision;
    portEXIT_CRITICAL(&mux);
    const int64_t utc = static_cast<int64_t>(time(nullptr));
    if (version == lastRevision && utc == lastUtc) return;
    const Snapshot next = buildSnapshot(s, utc);
    portENTER_CRITICAL(&mux);
    if (version != revision) { portEXIT_CRITICAL(&mux); return; }
    const bool changed = next.now.valid != current.now.valid;
    current = next;
    portEXIT_CRITICAL(&mux);
    lastUtc = utc;
    lastRevision = version;
    if (logChange && changed) {
        if (next.now.valid) {
            const unsigned sec = next.now.second_of_day;
            Serial.printf("[RTC] SYSTEM VALID %04u-%02u-%02u %02u:%02u:%02u offset=%d\n",
                unsigned(next.now.date.year), unsigned(next.now.date.month), unsigned(next.now.date.day),
                sec/3600, sec/60%60, sec%60, int(s.utcOffsetMinutes));
        } else Serial.println("[RTC] SYSTEM INVALID");
    }
}
}
bool validSettings(const Settings &s) {
    return s.utcOffsetMinutes >= -840 && s.utcOffsetMinutes <= 840 &&
        s.latitudeE6 >= -90000000 && s.latitudeE6 <= 90000000 &&
        s.longitudeE6 >= -180000000 && s.longitudeE6 <= 180000000 &&
        (s.locationValid == 0 || s.locationValid == 1);
}
Settings settings() {
    portENTER_CRITICAL(&mux);
    const Settings copy = config;
    portEXIT_CRITICAL(&mux);
    return copy;
}
Snapshot snapshot() {
    portENTER_CRITICAL(&mux);
    const Snapshot copy = current;
    portEXIT_CRITICAL(&mux);
    return copy;
}
bool init() {
    Preferences prefs;
    if (!prefs.begin("rtc", false)) {
        Serial.println("[RTC] NVS unavailable; time conditions disabled");
        return false;
    }
    Settings loaded{180,0,0,0};
    bool ok = true;
    if (prefs.isKey("settings1"))
        ok = prefs.getBytesLength("settings1") == sizeof(loaded) &&
             prefs.getBytes("settings1", &loaded, sizeof(loaded)) == sizeof(loaded) &&
             validSettings(loaded);
    prefs.end();
    if (!ok) {
        Serial.println("[RTC] NVS invalid; time conditions disabled");
        return false;
    }
    portENTER_CRITICAL(&mux);
    config = loaded;
    initialized = true;
    ++revision;
    portEXIT_CRITICAL(&mux);
    Serial.printf("[RTC] SYSTEM CLOCK, offset=%d, location=%s\n",
        int(loaded.utcOffsetMinutes), loaded.locationValid ? "SET" : "UNSET");
    refresh(true);
    return true;
}
void poll() {
    // Initialized before communications start; only main task calls poll.
    if (initialized) refresh(true);
}
bool readStatus(Status &status) {
    portENTER_CRITICAL(&mux);
    const bool ready = initialized;
    const Settings s = config;
    portEXIT_CRITICAL(&mux);
    if (!ready) return false;
    const int64_t utc = static_cast<int64_t>(time(nullptr));
    status.config = s;
    status.utcSeconds = utc;
    status.clock = buildSnapshot(s, utc);
    return true;
}
bool saveSettings(const Settings &s) {
    if (!initialized || !validSettings(s)) return false;
    const Settings old = settings();
    if (memcmp(&old, &s, sizeof(s)) == 0) return true;
    Preferences prefs;
    if (!prefs.begin("rtc", false)) return false;
    const bool ok = prefs.putBytes("settings1", &s, sizeof(s)) == sizeof(s);
    prefs.end();
    if (!ok) return false;
    portENTER_CRITICAL(&mux);
    config = s;
    ++revision;
    current.now.valid = false;  // main poll must publish a coherent new snapshot
    current.location.valid = false;
    portEXIT_CRITICAL(&mux);
    return true;
}
bool utcSupported(int64_t utc) {
    // Existing firmware trust window and actual toolchain time_t range.
    if (utc < trustedEpoch || utc >= INT64_C(4102444800)) return false;
    return static_cast<uint64_t>(utc) <= static_cast<uint64_t>((std::numeric_limits<time_t>::max)());
}
bool setUtc(int64_t utc) {
    if (!initialized || !utcSupported(utc)) return false;
    // Reject an unrepresentable local civil date before changing system time.
    const Settings s = settings();
    if (!RtcClockMath::localFromUtc(utc,s.utcOffsetMinutes,true).valid) return false;
    struct timeval tv{};
    tv.tv_sec = static_cast<time_t>(utc);
    tv.tv_usec = 0;
    if (settimeofday(&tv,nullptr) != 0) return false;
    portENTER_CRITICAL(&mux);
    ++revision;
    current.now.valid = false;
    current.location.valid = false;
    portEXIT_CRITICAL(&mux);
    return true;
}
}
