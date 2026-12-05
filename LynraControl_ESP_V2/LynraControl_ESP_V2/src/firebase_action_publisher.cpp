#include "firebase_tls.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

#include "firebase_action_publisher.h"
#include "firebase_session.h"
#include "firebase_monitor_config.h"
#include "wifi_config.h"
#include "device_api.h"
#include "program_identity.h"
#include <string.h>



namespace {
void logHttpHeap(const char* phase) {
    Serial.printf("[HEAP ACTION] %s t=%lu free=%u largest=%u min=%u\n",
        phase, (unsigned long)millis(), ESP.getFreeHeap(),
        ESP.getMaxAllocHeap(), ESP.getMinFreeHeap());
}
}
namespace
{
    uint32_t lastPublish = 0;
}

void FirebaseActionPublisher_Poll()
{
    if (!FirebaseMonitorConfig_IsEnabled())
        return;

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

    uint32_t revisionBefore = 0;
    uint32_t revisionAfter = 0;

    char programIdBefore[ProgramIdentity::kIdSize] = {};
    char programIdAfter[ProgramIdentity::kIdSize] = {};

    if (!DeviceApi::readActiveProgramId(
            programIdBefore, sizeof(programIdBefore)))
        return;

    if (!DeviceApi::readProgramRevision(revisionBefore))
        return;

    uint8_t counts[256]{};
    size_t ruleCount = 0;

    if (!DeviceApi::readRules(
            counts, sizeof(counts), ruleCount))
        return;

    JsonDocument doc;

    doc["revision"] = revisionBefore;
    doc["programId"] = programIdBefore;
    doc["ruleCount"] = ruleCount;
    doc["lastSeen"][".sv"] = "timestamp";

    size_t actionCount = 0;

    for (size_t r = 0; r < ruleCount; ++r)
    {
        for (size_t a = 0; a < counts[r]; ++a)
        {
            DeviceApi::ActionValues result{};

            DeviceApi::readActionValues(
                static_cast<uint8_t>(r),
                static_cast<uint8_t>(a),
                result);

            if (result.status != 0 &&
                result.status != 2)
                return;

            JsonObject action =
                doc["rules"][String(r + 1)]
                   [String(a + 1)].to<JsonObject>();

            action["type"] = result.type;
            action["status"] = result.status;

            if (result.status == 0)
            {
                for (uint8_t i = 0; i < result.count; ++i)
                {
                    action["values"]
                          [String(result.items[i].id)] =
                        result.items[i].value;
                }
            }

            ++actionCount;
        }
    }

    if (!DeviceApi::readActiveProgramId(
            programIdAfter, sizeof(programIdAfter)))
        return;

    if (!DeviceApi::readProgramRevision(revisionAfter))
        return;

    if (revisionBefore != revisionAfter ||
        strcmp(programIdBefore, programIdAfter) != 0)
    {
        Serial.println(
            "[ACTION CLOUD] PROGRAM CHANGED");
        return;
    }

    if (doc.overflowed())
    {
        Serial.println(
            "[ACTION CLOUD] JSON OVERFLOW");
        return;
    }

    char deviceId[13];

    snprintf(
        deviceId,
        sizeof(deviceId),
        "%02X%02X%02X%02X%02X%02X",
        info.deviceId[0], info.deviceId[1],
        info.deviceId[2], info.deviceId[3],
        info.deviceId[4], info.deviceId[5]);

    String body;

    if (serializeJson(doc, body) != measureJson(doc))
        return;

    String url =
        String(FIREBASE_RTDB_URL) +
        "/devices/" + deviceId +
        "/actions.json?auth=" + token;

    WiFiClientSecure client;
    if (!FirebaseTls_Prepare(client)) return;

    HTTPClient http;

    if (!http.begin(client, url))
        return;

    http.setConnectTimeout(5000);
    http.setTimeout(5000);

    http.addHeader(
        "Content-Type", "application/json");

    logHttpHeap("BEFORE REQUEST");
    const int httpCode = http.PUT(body);
    logHttpHeap("AFTER REQUEST");

    Serial.printf(
        "[ACTION CLOUD] HTTP=%d REV=%lu RULES=%u ACTIONS=%u BYTES=%u\n",
        httpCode,
        (unsigned long)revisionBefore,
        (unsigned)ruleCount,
        (unsigned)actionCount,
        (unsigned)body.length());

    logHttpHeap("BEFORE END");
    http.end();
    logHttpHeap("AFTER END");
}
