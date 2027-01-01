#include "firebase_tls.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

#include "firebase_live_publisher.h"
#include "firebase_session.h"
#include "wifi_config.h"
#include "device_api.h"
#include "analog_cloud_snapshot.h"
#include "firebase_monitor_config.h"


namespace {
void logHttpHeap(const char* phase) {
    Serial.printf("[HEAP LIVE] %s t=%lu free=%u largest=%u min=%u\n",
        phase, (unsigned long)millis(), ESP.getFreeHeap(),
        ESP.getMaxAllocHeap(), ESP.getMinFreeHeap());
}
}
namespace
{
    uint32_t lastPublish = 0;
    bool publishSuccess = false;
    uint32_t lastSuccess = 0;
}

void FirebaseLivePublisher_Poll()
{
    if (!FirebaseMonitorConfig_IsEnabled())
    {
        FirebaseLivePublisher_ResetStatus();
        return;
    }

    const String &token = FirebaseSession_IdToken();

    if (token.isEmpty())
        return;

    const uint32_t now = millis();

    if (now - lastPublish <
        FirebaseMonitorConfig_PublishInterval())
        return;

    lastPublish = now;

    DeviceApi::DeviceInfo info{};

    if (!DeviceApi::readInfo(info))
        return;

    char deviceId[13];

    snprintf(
        deviceId,
        sizeof(deviceId),
        "%02X%02X%02X%02X%02X%02X",
        info.deviceId[0], info.deviceId[1],
        info.deviceId[2], info.deviceId[3],
        info.deviceId[4], info.deviceId[5]);

    DeviceApi::LiveSnapshot snapshot{};


    if (!DeviceApi::readLiveSnapshot(snapshot))
        return;

    DeviceApi::IoSettings settings{};
    if (!DeviceApi::readIoSettings(settings)) {
        // Fail closed for remote control, but keep monitoring available.
        settings.cloudInputMask = 0;
        settings.cloudOutputMask = 0;
    }

    JsonDocument doc;
    doc["inputCount"] = info.inputs;
    doc["outputCount"] = info.outputs;
    doc["cloudInputMask"] = settings.cloudInputMask;
    doc["cloudOutputMask"] = settings.cloudOutputMask;

    doc["state"] = snapshot.state;
    doc["inputs"] = snapshot.inputs;
    doc["outputs"] = snapshot.outputs;
    doc["manual"] = snapshot.manual;
    doc["uptimeMs"] = snapshot.uptimeMs;
    doc["lastSeen"][".sv"] = "timestamp";

    // Always replace A1 payload, including when not configured or read fails.
    // No commissioning samples or test-derived values in remote telemetry.
    PlcAnalogSnapshot source{};
    const bool readOK = plcReadAnalogSnapshot(source);
    const auto a = cloudAnalogSnapshot(source, readOK, snapshot.state);
    auto analog = doc["analogA1"].to<JsonObject>();
    analog["version"] = 1;
    analog["configured"] = a.configured;
    analog["ready"] = a.hardwareReady;
    analog["present"] = a.present;
    analog["valid"] = a.valid;
    analog["type"] = a.type;
    analog["decimals"] = a.decimals;
    analog["minimum"] = a.minimum;
    analog["maximum"] = a.maximum;
    analog["unit"] = a.unit;
    analog["raw"] = a.raw;
    analog["scaled"] = a.scaled;

    String body;
    serializeJson(doc, body);

    String url =
        String(FIREBASE_RTDB_URL) +
        "/devices/" + deviceId +
        "/live.json?auth=" + token;

    WiFiClientSecure client;
    if (!FirebaseTls_Prepare(client)) return;

    HTTPClient http;

    if (!http.begin(client, url))
    {
        publishSuccess = false;
        return;
    }

    http.setConnectTimeout(5000);
    http.setTimeout(5000);

    http.addHeader("Content-Type", "application/json");

    logHttpHeap("BEFORE REQUEST");
    const int httpCode = http.PATCH(body);
    logHttpHeap("AFTER REQUEST");
    publishSuccess = (httpCode == 200);

    if (publishSuccess)
        lastSuccess = millis();

    Serial.printf(
        "[LIVE CLOUD] HTTP=%d STATE=%u IN=%08lX OUT=%08lX\n",
        httpCode,
        snapshot.state,
        (unsigned long)snapshot.inputs,
        (unsigned long)snapshot.outputs);

    logHttpHeap("BEFORE END");
    http.end();
    logHttpHeap("AFTER END");
}
bool FirebaseLivePublisher_IsHealthy()
{
    return FirebaseMonitorConfig_IsEnabled() &&
           publishSuccess &&
           (millis() - lastSuccess <
            FirebaseMonitorConfig_PublishInterval() + 15000UL);
}

void FirebaseLivePublisher_ResetStatus()
{
    publishSuccess = false;
    lastSuccess = 0;
}
