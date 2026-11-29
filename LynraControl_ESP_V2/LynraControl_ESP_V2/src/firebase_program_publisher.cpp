#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "firebase_program_publisher.h"
#include "firebase_session.h"
#include "firebase_monitor_config.h"
#include "device_api.h"
#include "program_identity.h"

namespace
{
    constexpr char SYNC_URL[] =
        "https://europe-west1-lynracontrol.cloudfunctions.net/syncDeviceProgram";

    constexpr uint32_t RETRY_INTERVAL = 60000;
    constexpr size_t MAX_PROGRAM_SIZE = 32768;

    char syncedId[ProgramIdentity::kIdSize] = {};
    char attemptedId[ProgramIdentity::kIdSize] = {};

    uint32_t lastAttempt = 0;

    String syncedUid;

    bool sendRequest(
        const char* deviceId,
        const char* programId,
        const char* programJson,
        bool& uploadRequired)
    {
        JsonDocument doc;

        doc["deviceId"] = deviceId;
        doc["programId"] = programId;

        if (programJson)
            doc["programJson"] = programJson;

        if (doc.overflowed())
            return false;

        String body;

        if (serializeJson(doc, body) != measureJson(doc))
            return false;

        WiFiClientSecure client;
        client.setInsecure(); // Gecici prototip

        HTTPClient http;

        if (!http.begin(client, SYNC_URL))
            return false;

        http.setConnectTimeout(5000);
        http.setTimeout(35000);

        http.addHeader(
            "Content-Type", "application/json");

        http.addHeader(
            "Authorization",
            "Bearer " + FirebaseSession_IdToken());

        const int httpCode = http.POST(body);

        Serial.printf(
            "[PROGRAM CLOUD] %s HTTP=%d\n",
            programJson ? "UPLOAD" : "CHECK",
            httpCode);

        bool ok = false;

        if (httpCode == 200)
        {
            JsonDocument response;

            if (!deserializeJson(
                    response, http.getString()))
            {
                const char* returnedId =
                    response["programId"] | "";

                if ((response["ok"] | false) &&
                    strcmp(returnedId, programId) == 0 &&
                    response["uploadRequired"].is<bool>())
                {
                    uploadRequired =
                        response["uploadRequired"].as<bool>();

                    ok = true;
                }
            }
        }

        http.end();

        return ok;
    }
}

void FirebaseProgramPublisher_Poll()
{
    if (!FirebaseMonitorConfig_IsEnabled())
        return;

    const String& uid = FirebaseSession_Uid();

    if (uid.isEmpty() ||
        FirebaseSession_IdToken().isEmpty())
        return;

    if (syncedUid != uid)
    {
        syncedUid = uid;
        syncedId[0] = '\0';
        attemptedId[0] = '\0';
    }

    char programId[ProgramIdentity::kIdSize] = {};

    if (!DeviceApi::readActiveProgramId(
            programId, sizeof(programId)))
        return;

    if (strcmp(syncedId, programId) == 0)
        return;

    const uint32_t now = millis();

    if (strcmp(attemptedId, programId) == 0 &&
        now - lastAttempt < RETRY_INTERVAL)
        return;

    memcpy(attemptedId, programId, sizeof(attemptedId));

    lastAttempt = now;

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

    bool uploadRequired = false;

    if (!sendRequest(
            deviceId, programId,
            nullptr, uploadRequired))
        return;

    if (uploadRequired)
    {
        uint8_t* buffer = static_cast<uint8_t*>(
            heap_caps_malloc(
                MAX_PROGRAM_SIZE + 1,
                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));

        if (!buffer)
        {
            Serial.println(
                "[PROGRAM CLOUD] PSRAM ALLOC FAILED");
            return;
        }

        size_t length = 0;

        bool ok = DeviceApi::readProgramSnapshot(
            buffer,
            MAX_PROGRAM_SIZE,
            length,
            programId);

        if (ok)
        {
            buffer[length] = '\0';

            ok = sendRequest(
                deviceId,
                programId,
                reinterpret_cast<const char*>(buffer),
                uploadRequired);
        }

        heap_caps_free(buffer);

        if (!ok || uploadRequired)
            return;

        Serial.println("[PROGRAM CLOUD] UPLOAD OK");
    }
    else
    {
        Serial.println("[PROGRAM CLOUD] ALREADY SYNCED");
    }

    memcpy(syncedId, programId, sizeof(syncedId));

    Serial.printf(
        "[PROGRAM CLOUD] SYNC OK ID=%s\n",
        syncedId);
}