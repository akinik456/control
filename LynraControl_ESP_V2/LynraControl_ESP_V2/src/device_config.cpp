#include "device_config.h"
#include <Preferences.h>
#include <atomic>

namespace DeviceConfig {
static std::atomic<bool> rs232Events{false};
bool init() {
    Preferences prefs;
    if (!prefs.begin("device", false)) return false;
    const bool enabled = prefs.getBool("rs232_events", false);
    prefs.end();
    rs232Events.store(enabled);
    return true;
}
bool rs232EventsEnabled() { return rs232Events.load(); }
// Called under DeviceAccess guard.
bool saveRs232Events(bool enabled) {
    if (rs232Events.load() == enabled) return true;
    Preferences prefs;
    if (!prefs.begin("device", false)) return false;
    const size_t written = prefs.putBool("rs232_events", enabled);
    prefs.end();
    if (written != 1) return false;
    rs232Events.store(enabled);
    return true;
}
}
