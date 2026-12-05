#include "firebase_tls.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <mbedtls/sha256.h>
#include "device_access.h"
#include <string.h>

#include "firebase_program_publisher.h"
#include "firebase_session.h"
#include "firebase_monitor_config.h"
#include "device_api.h"
#include "program_identity.h"
#include "plc_program_store.h"


namespace {
void logHttpHeap(const char* phase) {
    Serial.printf("[HEAP PROGRAM] %s t=%lu free=%u largest=%u min=%u\n",
        phase, (unsigned long)millis(), ESP.getFreeHeap(),
        ESP.getMaxAllocHeap(), ESP.getMinFreeHeap());
}
}
namespace
{
    constexpr char SYNC_URL[] =
        "https://europe-west1-lynracontrol.cloudfunctions.net/syncDeviceProgram";

    constexpr uint32_t RETRY_INTERVAL = 60000;

    char syncedId[ProgramIdentity::kIdSize] = {};
    char attemptedId[ProgramIdentity::kIdSize] = {};

    uint32_t lastAttempt = 0;

    String syncedUid;

    bool buildBody(const char* deviceId, const char* programId,
                   const char* programJson, String& body)
    {
        JsonDocument doc;
        doc["deviceId"] = deviceId;
        doc["programId"] = programId;
        if (programJson)
            doc["programJson"] = programJson;
        if (doc.overflowed()) return false;
        const size_t expected = measureJson(doc);
        if (!body.reserve(expected)) return false;
        return serializeJson(doc, body) == expected && body.length() == expected;
    }

    struct AccessGuard {
        bool held = DeviceAccess::take(pdMS_TO_TICKS(1000));
        ~AccessGuard() { if (held) DeviceAccess::give(); }
    };
    // Stream the JSON envelope and escape the snapshot as a JSON string.
    // No full serialized upload body is allocated.
    class ProgramBodyStream : public Stream
    {
        char prefix[160];
        PlcProgramStore::Snapshot snapshot{};
        char expectedId[ProgramIdentity::kIdSize]{};
        uint8_t buffer[512];
        size_t bufferPos = 0, bufferLength = 0;
        bool failed = false;
        bool refill() {
            AccessGuard guard;
            char current[ProgramIdentity::kIdSize]{};
            if (!guard.held || DeviceAccess::currentLock() != DeviceAccess::Lock::None ||
                !DeviceApi::readActiveProgramId(current, sizeof(current)) ||
                strcmp(current, expectedId) != 0) return false;
            bufferLength = length - pos;
            if (bufferLength > sizeof(buffer)) bufferLength = sizeof(buffer);
            bufferPos = 0;
            return PlcProgramStore::readSnapshot(snapshot, pos, buffer, bufferLength);
        }
        size_t length, prefixLength, prefixPos = 0, pos = 0;
        size_t remaining = 0;
        char pending[6];
        size_t pendingPos = 0, pendingLength = 0, suffixPos = 0;
        static size_t encode(uint8_t c, char* out)
        {
            if (c == '"' || c == '\\') { out[0]='\\'; out[1]=c; return 2; }
            if (c < 32) {
                const char* hex="0123456789abcdef";
                out[0]='\\'; out[1]='u'; out[2]='0'; out[3]='0';
                out[4]=hex[c>>4]; out[5]=hex[c&15]; return 6;
            }
            out[0]=c; return 1;
        }
    public:
        ProgramBodyStream(const char* deviceId, const char* programId)
            : length(0), prefixLength(0)
        {
            memcpy(expectedId, programId, sizeof(expectedId));
            int n=snprintf(prefix,sizeof(prefix),
                "{\"deviceId\":\"%s\",\"programId\":\"%s\",\"programJson\":\"",
                deviceId,programId);
            if (n<=0 || size_t(n)>=sizeof(prefix)) return;
            prefixLength=size_t(n);
            AccessGuard guard;
            char current[ProgramIdentity::kIdSize]{};
            if (!guard.held || DeviceAccess::currentLock()!=DeviceAccess::Lock::None ||
                !DeviceApi::readActiveProgramId(current,sizeof(current)) ||
                strcmp(current,expectedId)!=0 || !PlcProgramStore::openSnapshot(snapshot)) return;
            length=snapshot.length;
            mbedtls_sha256_context sha;
            mbedtls_sha256_init(&sha);
            bool ok=mbedtls_sha256_starts_ret(&sha,0)==0;
            size_t total=prefixLength+2;
            for(size_t offset=0;ok && offset<length;) {
                size_t count=length-offset;
                if(count>sizeof(buffer)) count=sizeof(buffer);
                ok=PlcProgramStore::readSnapshot(snapshot,offset,buffer,count) &&
                   mbedtls_sha256_update_ret(&sha,buffer,count)==0;
                if(!ok) break;
                char tmp[6];
                for(size_t i=0;i<count;++i) total+=encode(buffer[i],tmp);
                offset+=count;
            }
            uint8_t hash[32];
            if(ok) ok=mbedtls_sha256_finish_ret(&sha,hash)==0;
            mbedtls_sha256_free(&sha);
            const char* hex="0123456789abcdef";
            for(size_t i=0;ok && i<32;++i)
                ok=expectedId[2*i]==hex[hash[i]>>4] && expectedId[2*i+1]==hex[hash[i]&15];
            if(ok) remaining=total;
        }
        bool complete() const { return !failed && remaining==0; }
        size_t size() const { return remaining; }
        int available() override { return failed ? 0 : static_cast<int>(remaining); }
        int peek() override
        {
            if (failed || !remaining) return -1;
            if(prefixPos<prefixLength) return uint8_t(prefix[prefixPos]);
            if(pendingPos<pendingLength) return uint8_t(pending[pendingPos]);
            if(pos<length) {
                if(bufferPos==bufferLength && !refill()) { failed=true; return -1; }
                pendingLength=encode(buffer[bufferPos++],pending); ++pos; pendingPos=0;
                return uint8_t(pending[0]);
            }
            return suffixPos==0 ? '"' : '}';
        }
        int read() override
        {
            int c=peek(); if(c<0) return -1;
            if(prefixPos<prefixLength) ++prefixPos;
            else if(pendingPos<pendingLength) ++pendingPos;
            else ++suffixPos;
            --remaining; return c;
        }
        void flush() override {}
        size_t write(uint8_t) override { return 0; }
    };

    bool sendRequest(const char* programId, String& body,
                     bool isUpload, bool& uploadRequired,
                     ProgramBodyStream* stream = nullptr)
    {
        WiFiClientSecure client;
        if (!FirebaseTls_Prepare(client)) return false;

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

        Serial.printf("[PROGRAM CLOUD] BEFORE TLS free=%u largest=%u min=%u\n",
                      ESP.getFreeHeap(), ESP.getMaxAllocHeap(), ESP.getMinFreeHeap());
        logHttpHeap("BEFORE REQUEST");
    const int httpCode = stream
            ? http.sendRequest("POST", stream, stream->size())
            : http.POST(body);
    logHttpHeap("AFTER REQUEST");

        Serial.printf(
            "[PROGRAM CLOUD] %s HTTP=%d\n",
            isUpload ? "UPLOAD" : "CHECK",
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

        logHttpHeap("BEFORE END");
    http.end();
    logHttpHeap("AFTER END");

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

    {
        String body;
        if (!buildBody(deviceId, programId, nullptr, body) ||
            !sendRequest(programId, body, false, uploadRequired))
            return;
    }

    if (uploadRequired)
    {
        String body;
        ProgramBodyStream stream(deviceId, programId);
        if (!stream.size()) {
            Serial.println("[PROGRAM CLOUD] SNAPSHOT INVALID");
            return;
        }
        const bool ok = sendRequest(programId, body, true, uploadRequired, &stream) && stream.complete();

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