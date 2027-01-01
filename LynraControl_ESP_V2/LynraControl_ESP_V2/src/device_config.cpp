#include "device_config.h"
#include <Preferences.h>
#include "device_identity.h"
#include "hardware_profile.h"
#include <atomic>
#include <string.h>

namespace DeviceConfig {
const char* kModel = "UNCONFIGURED";
const char* kHardwareVersion = "UNCONFIGURED";
uint8_t kInputCount = 0, kOutputCount = 0;
bool hardwareReady() { return HardwareProfile::selected() != nullptr; }
bool configureHardware() {
    if (!DeviceIdentity_IsActivated()) return false;
    const auto& id = DeviceIdentity_Get();
    if (!HardwareProfile::select(id.hardwareProfile,id.di,id.dout,id.ai,id.ao)) return false;
    kModel = id.model;
    kHardwareVersion = id.pcbRevision;
    kInputCount = id.di;
    kOutputCount = id.dout;
    return true;
}

static std::atomic<bool> rs232Events{false};
static IoSettings ioSettings{};
static bool ioReady = false;
static std::atomic<bool> testHold{true};
static uint32_t channelMask(uint8_t count) {
    return count >= 32 ? UINT32_MAX : (uint32_t(1) << count) - 1;
}
bool validIoSettings(const IoSettings &s) {
    return !((s.modbusInputMask | s.cloudInputMask) & ~channelMask(kInputCount)) &&
           !((s.modbusOutputMask | s.cloudOutputMask) & ~channelMask(kOutputCount)) &&
           !(s.modbusInputMask & s.cloudInputMask) &&
           !(s.modbusOutputMask & s.cloudOutputMask);
}
bool readIoSettings(IoSettings &settings) {
    if (!ioReady) return false;
    settings = ioSettings;
    return true;
}
bool saveIoSettings(const IoSettings &settings) {
    if (!ioReady || !validIoSettings(settings)) return false;
    if (memcmp(&ioSettings, &settings, sizeof(settings)) == 0) return true;
    Preferences prefs;
    if (!prefs.begin("device", false)) return false;
    const size_t written = prefs.putBytes("io_settings", &settings, sizeof(settings));
    prefs.end();
    if (written != sizeof(settings)) return false;
    ioSettings = settings;
    return true;
}
bool init() {
    ioReady = false;
    testHold.store(true);
    Preferences prefs;
    if (!prefs.begin("device", false)) return false;
    const bool enabled = prefs.getBool("rs232_events", false);
    const bool hold = prefs.isKey("test_hold") ? prefs.getUChar("test_hold", 2) != 0 : false;
    IoSettings loaded{};
    bool ok = true;
    if (prefs.isKey("io_settings")) {
        ok = prefs.getBytesLength("io_settings") == sizeof(loaded) &&
             prefs.getBytes("io_settings", &loaded, sizeof(loaded)) == sizeof(loaded) &&
             validIoSettings(loaded);
    }
    prefs.end();
    rs232Events.store(enabled);
    testHold.store(hold || !ok);
    if (ok) ioSettings = loaded;
    ioReady = ok;
    return ok;
}
bool commissioningHold() { return testHold.load(); }
bool setCommissioningHold(bool enabled) {
    if (!ioReady) return false;
    if (testHold.load()==enabled) return true;
    Preferences prefs;
    if (!prefs.begin("device", false)) return false;
    const size_t n = prefs.putUChar("test_hold", enabled ? 1 : 0);
    prefs.end();
    if(n!=1) return false;
    testHold.store(enabled);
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
