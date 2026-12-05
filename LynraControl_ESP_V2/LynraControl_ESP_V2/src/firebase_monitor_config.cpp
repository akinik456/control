#include "firebase_tls.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

#include "firebase_monitor_config.h"
#include "firebase_device_registry.h"
#include "firebase_session.h"
#include "wifi_config.h"
#include "device_api.h"

namespace
{
    constexpr uint32_t POLL_INTERVAL = 60000;
    constexpr uint32_t DEFAULT_PUBLISH_INTERVAL = 5000;

    bool attempted = false;
    bool healthy = false;
    bool enabled = false;

    uint32_t lastAttempt = 0;
    uint32_t lastSuccess = 0;
    uint32_t publishInterval = DEFAULT_PUBLISH_INTERVAL;
}

void FirebaseMonitorConfig_Reset()
{
    attempted = false;
    healthy = false;
    enabled = false;

    lastAttempt = 0;
    lastSuccess = 0;
    publishInterval = DEFAULT_PUBLISH_INTERVAL;
}

bool FirebaseMonitorConfig_IsHealthy()
{
    return healthy &&
           FirebaseDeviceRegistry_IsRegistered() &&
           WiFi.status() == WL_CONNECTED &&
           !FirebaseSession_IdToken().isEmpty() &&
           millis() - lastSuccess < 75000UL;
}

bool FirebaseMonitorConfig_IsEnabled()
{
    return FirebaseMonitorConfig_IsHealthy() && enabled;
}

uint32_t FirebaseMonitorConfig_PublishInterval()
{
    return publishInterval;
}

void FirebaseMonitorConfig_Poll()
{
    if (WiFi.status() != WL_CONNECTED ||
        !FirebaseDeviceRegistry_IsRegistered() ||
        FirebaseSession_IdToken().isEmpty())
    {
        FirebaseMonitorConfig_Reset();
        return;
    }

    const uint32_t now = millis();

    if (attempted && now - lastAttempt < POLL_INTERVAL)
        return;

    attempted = true;
    lastAttempt = now;

    healthy = false;
    enabled = false;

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

    String url =
        String(FIREBASE_RTDB_URL) +
        "/devices/" + deviceId +
        "/config.json?auth=" +
        FirebaseSession_IdToken();

    WiFiClientSecure client;
    if (!FirebaseTls_Prepare(client)) return;

    HTTPClient http;

    if (!http.begin(client, url))
        return;

    http.setConnectTimeout(5000);
    http.setTimeout(5000);

    const int httpCode = http.GET();

    Serial.printf("[MON CONFIG] HTTP=%d\n", httpCode);

    if (httpCode == 200)
    {
        JsonDocument doc;

        if (!deserializeJson(doc, http.getString()))
        {
            if (doc["monitoringEnabled"].is<bool>() &&
                doc["publishIntervalMs"].is<uint32_t>())
            {
                const uint32_t interval =
                    doc["publishIntervalMs"].as<uint32_t>();

                if (interval >= 1000 && interval <= 600000)
                {
                    enabled =
                        doc["monitoringEnabled"].as<bool>();

                    publishInterval = interval;

                    healthy = true;
                    lastSuccess = millis();

                    Serial.printf(
                        "[MON CONFIG] ENABLED=%u INTERVAL=%lu\n",
                        enabled,
                        (unsigned long)publishInterval);
                }
            }
        }
    }

    http.end();
}