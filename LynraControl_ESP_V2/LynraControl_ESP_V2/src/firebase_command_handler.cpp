#include "firebase_command_handler.h"
#include "firebase_tls.h"
#include "wifi_config.h"
#include "device_api.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <atomic>
#include <new>
#include <stdlib.h>

namespace {
std::atomic<bool> running{false}, stopRequested{false};
String activeToken; // wifiTask only
uint32_t lastAttempt = 0;
struct Context { String token; String deviceId; };
bool alive() { return !stopRequested.load() && WiFi.status() == WL_CONNECTED; }

// Bounded line reader for HTTP chunk framing. No secrets in logs.
int nextByte(WiFiClientSecure& c, uint32_t& lastRx) {
    while (alive() && millis() - lastRx < 60000UL) {
        if (c.available() > 0) {
            int b = c.read();
            if (b >= 0) { lastRx = millis(); return b; }
        } else if (!c.connected()) return -1;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return -1;
}
bool readLine(WiFiClientSecure& c, uint32_t& lastRx, String& line, size_t limit) {
    line = "";
    for (;;) {
        int b = nextByte(c, lastRx);
        if (b < 0) return false;
        if (b == '\n') return true;
        if (b == '\r') continue;
        if (line.length() >= limit || !line.concat((char)b)) return false;
    }
}
void stream(Context& ctx) {
    WiFiClientSecure client;
    if (!alive() || !FirebaseTls_Prepare(client)) return;
    client.setHandshakeTimeout(5);
    HTTPClient http;
    const String url = String(FIREBASE_RTDB_URL) + "/devices/" + ctx.deviceId + "/commands.json?auth=" + ctx.token;
    if (!http.begin(client, url)) return;
    http.setConnectTimeout(5000);
    http.setTimeout(5000);
    http.setReuse(false);
    const char* headers[] = {"Transfer-Encoding", "Content-Type"};
    http.collectHeaders(headers, 2);
    http.addHeader("Accept", "text/event-stream");
    http.addHeader("Accept-Encoding", "identity");
    Serial.printf("[SSE] BEFORE heap=%u largest=%u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    const int code = http.GET();
    Serial.printf("[SSE] HTTP=%d heap=%u largest=%u min=%u\n", code, ESP.getFreeHeap(), ESP.getMaxAllocHeap(), ESP.getMinFreeHeap());
    if (code != 200 || !http.header("Content-Type").startsWith("text/event-stream")) { http.end(); return; }
    String encoding = http.header("Transfer-Encoding");
    encoding.toLowerCase();
    const bool chunked = encoding == "chunked";
    if (!encoding.isEmpty() && !chunked && encoding != "identity") { http.end(); return; }
    uint32_t lastRx = millis(), remaining = 0;
    bool chunkEnd = false;
    String line, event, data, framing;
    bool overflow = false;
    line.reserve(1024); data.reserve(1024);
    while (alive()) {
        if (chunked && remaining == 0) {
            if (chunkEnd && (nextByte(client,lastRx) != '\r' || nextByte(client,lastRx) != '\n')) break;
            if (!readLine(client,lastRx,framing,64)) break;
            char* end = nullptr;
            unsigned long n = strtoul(framing.c_str(), &end, 16);
            if (end == framing.c_str() || (*end && *end != ';') || n == 0 || n > 65536UL) break;
            remaining = n; chunkEnd = true;
        }
        int b = nextByte(client,lastRx);
        if (b < 0) break;
        if (chunked) --remaining;
        if (b == '\r') continue;
        if (b != '\n') {
            if (line.length() >= 1024 || !line.concat((char)b)) { overflow = true; break; }
            continue;
        }
        if (line.isEmpty()) {
            if (event == "put" || event == "patch" || event == "keep-alive") {
                Serial.printf("[SSE] EVENT=%s bytes=%u heap=%u largest=%u min=%u stack=%u\n", event.c_str(), (unsigned)data.length(), ESP.getFreeHeap(), ESP.getMaxAllocHeap(), ESP.getMinFreeHeap(), (unsigned)uxTaskGetStackHighWaterMark(nullptr));
            } else if (event == "cancel" || event == "auth_revoked") {
                Serial.println("[SSE] ACCESS CLOSED"); break;
            }
            event = ""; data = "";
        } else if (line.startsWith("event:")) {
            event = line.substring(6); event.trim();
        } else if (line.startsWith("data:")) {
            if (data.length() + line.length() > 1024) { overflow = true; break; }
            data += line.substring(5);
        }
        line = "";
    }
    if (overflow) Serial.println("[SSE] FRAME LIMIT");
    http.end();
}
void worker(void* arg) {
    Context* ctx = static_cast<Context*>(arg);
    stream(*ctx);
    delete ctx;
    Serial.printf("[SSE] CLOSED heap=%u largest=%u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    running.store(false);
    vTaskDelete(nullptr);
}
}
void FirebaseCommandHandler_Stop() { stopRequested.store(true); }
bool FirebaseCommandHandler_IsStopped() { return !running.load(); }
void FirebaseCommandHandler_Poll(const String& token, bool enabled) {
    if (!enabled || token.isEmpty() || WiFi.status() != WL_CONNECTED) { FirebaseCommandHandler_Stop(); return; }
    if (running.load()) {
        if (activeToken != token) FirebaseCommandHandler_Stop();
        return;
    }
    if (millis() - lastAttempt < 10000UL) return;
    lastAttempt = millis();
    DeviceApi::DeviceInfo info{};
    if (!DeviceApi::readInfo(info)) return;
    char id[13];
    snprintf(id,sizeof(id),"%02X%02X%02X%02X%02X%02X",info.deviceId[0],info.deviceId[1],info.deviceId[2],info.deviceId[3],info.deviceId[4],info.deviceId[5]);
    Context* ctx = new(std::nothrow) Context{token, String(id)};
    if (!ctx || ctx->token != token || ctx->deviceId != id) { delete ctx; return; }
    activeToken = token;
    if (activeToken != token) { delete ctx; return; }
    stopRequested.store(false);
    running.store(true);
    if (xTaskCreate(worker,"firebaseSSE",8192,ctx,1,nullptr) != pdPASS) {
        delete ctx; running.store(false); Serial.println("[SSE] TASK CREATE FAILED");
    }
}
