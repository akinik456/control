#include "firebase_tls.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

#include "firebase_device_registry.h"
#include "firebase_session.h"
#include "device_api.h"
#include "device_license.h"

namespace
{
    constexpr char REGISTER_URL[] =
        "https://europe-west1-lynracontrol.cloudfunctions.net/registerDevice";

    constexpr uint32_t RETRY_INTERVAL = 60000;

    bool registered = false;
    bool attempted = false;
    uint32_t lastAttempt = 0;
    String registeredUid;
}

bool FirebaseDeviceRegistry_IsRegistered()
{
    return registered &&
           registeredUid == FirebaseSession_Uid();
}

void FirebaseDeviceRegistry_Poll()
{
    if (WiFi.status() != WL_CONNECTED)
        return;

    const String &uid = FirebaseSession_Uid();
    const String &token = FirebaseSession_IdToken();

    if (uid.isEmpty() || token.isEmpty())
        return;

    if (FirebaseDeviceRegistry_IsRegistered())
        return;

    const uint32_t now = millis();

    if (attempted && now - lastAttempt < RETRY_INTERVAL)
        return;

    attempted = true;
    lastAttempt = now;
    registered = false;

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

    char pairingCode[20];
    char activationCode[87];

    if (!DeviceApi::readPairingCode(
            pairingCode, sizeof(pairingCode)))
        return;

    if (!DeviceLicense_ReadWifiCode(
            activationCode, sizeof(activationCode)))
        return;

    JsonDocument doc;

    doc["deviceId"] = deviceId;
    doc["pairingCode"] = pairingCode;
    doc["activationCode"] = activationCode;
    doc["model"] = info.model;
    doc["serialNumber"] = info.serial;
    doc["hardwareVersion"] = info.hardware;
    doc["firmwareVersion"] = info.firmware;

    String body;
    serializeJson(doc, body);

    WiFiClientSecure client;
    if (!FirebaseTls_Prepare(client)) return;

    HTTPClient http;

    if (!http.begin(client, REGISTER_URL))
        return;

    http.setConnectTimeout(5000);
    http.setTimeout(10000);

    http.addHeader("Content-Type", "application/json");
    http.addHeader("Authorization", "Bearer " + token);

    const int httpCode = http.POST(body);

    Serial.printf("[REGISTRY] HTTP=%d\n", httpCode);

    if (httpCode == 200)
    {
        JsonDocument response;

        if (!deserializeJson(response, http.getString()))
        {
            const char *returnedId =
                response["deviceId"] | "";

            if ((response["ok"] | false) &&
                strcmp(returnedId, deviceId) == 0)
            {
                registeredUid = uid;
                registered = true;

                Serial.printf(
                    "[REGISTRY] OK ID=%s EXISTING=%u\n",
                    deviceId,
                    response["alreadyRegistered"] | false);
            }
        }
    }

    http.end();
}