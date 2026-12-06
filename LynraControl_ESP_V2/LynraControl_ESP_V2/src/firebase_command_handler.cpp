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
#include <ArduinoJson.h>
#include <sys/time.h>
#include <string.h>
#include <freertos/queue.h>

namespace {
std::atomic<bool> running{false}, stopRequested{false};
String activeToken; // wifiTask only
uint32_t lastAttempt = 0;
struct CommandAck { char id[65]; char status[24]; };
static QueueHandle_t ackQueue = nullptr;
static uint32_t lastAckAttempt = 0;
void enqueueAck(const char* id, const char* status) {
    CommandAck ack{};
    snprintf(ack.id, sizeof(ack.id), "%s", id);
    snprintf(ack.status, sizeof(ack.status), "%s", status);
    if (!ackQueue || xQueueSend(ackQueue, &ack, 0) != pdTRUE)
        Serial.println("[ACK] QUEUE FULL");
}

struct Context { String token; String deviceId; };
bool alive() { return !stopRequested.load() && WiFi.status() == WL_CONNECTED; }

// Test build: execute only validated cloud manual commands.
// Retain consumed IDs across SSE reconnects for their entire validity window.
struct SeenCommand { char id[65]; uint64_t expires; };
static SeenCommand seen[64]{};

bool consumeCommand(const char* id, uint64_t expires, uint64_t now) {
    SeenCommand* freeSlot = nullptr;
    for (auto& entry : seen) {
        if (entry.id[0] && entry.expires > now) {
            if (strcmp(entry.id, id) == 0) {
                Serial.println("[CMD] REJECT DUPLICATE");
                return false;
            }
        } else if (!freeSlot) freeSlot = &entry;
    }
    if (!freeSlot) {
        Serial.println("[CMD] REJECT CACHE FULL");
        return false;
    }
    memcpy(freeSlot->id, id, strlen(id) + 1);
    freeSlot->expires = expires;
    return true;
}
void validateCommand(const String& event, const String& data, bool& initialSeen) {
    if (event != "put" && event != "patch") return;
    JsonDocument doc;
    if (deserializeJson(doc, data, DeserializationOption::NestingLimit(5))) {
        Serial.println("[CMD] REJECT JSON"); return;
    }
    const char* path = doc["path"] | "";
    if (!initialSeen) {
        if (event == "put" && strcmp(path, "/") == 0 && doc.as<JsonObjectConst>().containsKey("data")) {
            initialSeen = true;
            Serial.println("[CMD] INITIAL SNAPSHOT IGNORED");
        }
        return;
    }
    // A command is one atomic replacement of the commands node.
    if (event != "put" || strcmp(path, "/") != 0) {
        Serial.println("[CMD] REJECT PARTIAL"); return;
    }
    if (doc["data"].isNull()) return;
    JsonObjectConst cmd = doc["data"].as<JsonObjectConst>();
    if (cmd.isNull()) { Serial.println("[CMD] REJECT SCHEMA"); return; }
    const char* id = cmd["id"] | "";
    const char* type = cmd["type"] | "";
    size_t len = strlen(id);
    if (len < 16 || len > 64) { Serial.println("[CMD] REJECT ID"); return; }
    for (size_t i = 0; i < len; ++i) {
        char c = id[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_')) {
            Serial.println("[CMD] REJECT ID"); return;
        }
    }
    const bool io = !strcmp(type, "SET_INPUT") || !strcmp(type, "SET_OUTPUT");
    const bool manual = !strcmp(type, "MANUAL");
    const bool heartbeat = !strcmp(type, "HEARTBEAT");
    if (!io && !manual && !heartbeat) { Serial.println("[CMD] REJECT TYPE"); return; }
    if (cmd.size() != (io ? 6U : manual ? 5U : 4U) ||
        !cmd["createdAt"].is<uint64_t>() || !cmd["expiresAt"].is<uint64_t>() ||
        ((io || manual) && !cmd["value"].is<bool>()) ||
        (io && !cmd["index"].is<uint8_t>())) {
        Serial.printf("[CMD] REJECT SCHEMA fields=%u expected=%u createdAt=%d expiresAt=%d value=%d index=%d\n",
            (unsigned)cmd.size(), (unsigned)(io ? 6U : manual ? 5U : 4U),
            (int)cmd["createdAt"].is<uint64_t>(), (int)cmd["expiresAt"].is<uint64_t>(),
            (int)cmd["value"].is<bool>(), (int)cmd["index"].is<uint8_t>());
        return;
    }
    if (io) {
        DeviceApi::DeviceInfo info{};
        if (!DeviceApi::readInfo(info) || cmd["index"].as<uint8_t>() >=
            (!strcmp(type, "SET_INPUT") ? info.inputs : info.outputs)) {
            Serial.println("[CMD] REJECT INDEX"); return;
        }
    }
    timeval tv{};
    if (gettimeofday(&tv, nullptr) != 0 || tv.tv_sec < 1767225600LL) {
        Serial.println("[CMD] REJECT CLOCK"); return;
    }
    uint64_t now = uint64_t(tv.tv_sec) * 1000ULL + tv.tv_usec / 1000;
    uint64_t created = cmd["createdAt"].as<uint64_t>();
    uint64_t expires = cmd["expiresAt"].as<uint64_t>();
    if (expires <= created || expires - created > 10000ULL  ||
        created > now || expires <= now) {
        Serial.println("[CMD] REJECT TIME"); return;
    }
    if (!alive()) return;
    if (!ackQueue || uxQueueSpacesAvailable(ackQueue) == 0) {
        Serial.println("[CMD] REJECT ACK BUSY"); return;
    }
    if (!consumeCommand(id, expires, now)) return;
    using DeviceAccess::Channel;
    bool ok = false;
    if (manual) {
        ok = DeviceApi::setManualMode(Channel::Wifi, cmd["value"].as<bool>());
    } else if (heartbeat) {
        ok = DeviceApi::refreshCloudManual();
    } else if (!strcmp(type, "SET_INPUT")) {
        ok = DeviceApi::setInput(Channel::Wifi, cmd["index"].as<uint8_t>(), cmd["value"].as<bool>());
    } else if (!strcmp(type, "SET_OUTPUT")) {
        ok = DeviceApi::setOutput(Channel::Wifi, cmd["index"].as<uint8_t>(), cmd["value"].as<bool>());
    }
    enqueueAck(id, ok ? "EXECUTED" : "REJECT_API");
    Serial.printf("[CMD] %s type=%s id=%s\n", ok ? "EXECUTED" : "REJECT API", type, id);
}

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
    bool initialSeen = false;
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
                validateCommand(event, data, initialSeen);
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
    if (!ackQueue) {
        ackQueue = xQueueCreate(8, sizeof(CommandAck));
        if (!ackQueue) return;
    }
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

// Called only by wifiTask, never from the SSE worker.
void FirebaseCommandHandler_PublishAck(const String& token, bool enabled) {
    if (!enabled || token.isEmpty() || WiFi.status() != WL_CONNECTED || !ackQueue) return;
    CommandAck ack{};
    if (xQueuePeek(ackQueue, &ack, 0) != pdTRUE) return;
    if (millis() - lastAckAttempt < 1000UL) return;
    lastAckAttempt = millis();
    DeviceApi::DeviceInfo info{};
    if (!DeviceApi::readInfo(info)) return;
    char id[13];
    snprintf(id,sizeof(id),"%02X%02X%02X%02X%02X%02X",info.deviceId[0],info.deviceId[1],info.deviceId[2],info.deviceId[3],info.deviceId[4],info.deviceId[5]);
    WiFiClientSecure client;
    if (!FirebaseTls_Prepare(client)) return;
    client.setHandshakeTimeout(5);
    HTTPClient http;
    String url = String(FIREBASE_RTDB_URL) + "/devices/" + id + "/commandAck.json?auth=" + token;
    if (!http.begin(client, url)) return;
    http.setConnectTimeout(5000);
    http.setTimeout(5000);
    http.setReuse(false);
    http.addHeader("Content-Type", "application/json");
    JsonDocument doc;
    doc["id"] = ack.id;
    doc["status"] = ack.status;
    doc["lastSeen"][".sv"] = "timestamp";
    String body;
    serializeJson(doc, body);
    int code = http.PUT(body);
    http.end();
    Serial.printf("[ACK] HTTP=%d id=%s\n", code, ack.id);
    if (code == 200) xQueueReceive(ackQueue, &ack, 0);
}
