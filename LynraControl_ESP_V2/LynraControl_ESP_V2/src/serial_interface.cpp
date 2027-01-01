#include "device_identity.h"
#include <Arduino.h>
#include "sdkconfig.h"
#include "board_pins.h"
#include <string.h>
#include "serial_interface.h"
#include "device_api.h"
#include "plc_manager.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include "rtc_service.h"

namespace {
// Both supported targets now use UART2 for RS232.
static_assert(BoardPins::rs232Uart == 2, "RS232 UART assignment");
HardwareSerial &rs232 = Serial2;
constexpr size_t kLineSize = 64;
constexpr size_t kRxBudget = 64;
char line[kLineSize];
size_t length = 0;
bool invalid = false;

// Parse a one-based index without overflow or silent truncation.
bool parseActionIndex(const char *&p, uint8_t &index) {
    unsigned value = 0;
    if (*p < '0' || *p > '9') return false;
    while (*p >= '0' && *p <= '9') {
        value = value * 10 + static_cast<unsigned>(*p++ - '0');
        if (value > 256) return false;
    }
    if (value == 0) return false;
    index = static_cast<uint8_t>(value - 1);
    return true;
}

void printAction(uint8_t rule, uint8_t action, bool all) {
    DeviceApi::ActionValues result{};
    DeviceApi::readActionValues(rule, action, result);
    if (result.status == 1) {
        if (all) rs232.printf("ERR RULE=%u ACTION=%u ACTION_UNAVAILABLE\r\n", unsigned(rule)+1, unsigned(action)+1);
        else rs232.println("ERR ACTION_UNAVAILABLE");
        return;
    }
    if (result.status == 2) {
        if (all) rs232.printf("ERR RULE=%u ACTION=%u NO_VALUES\r\n", unsigned(rule)+1, unsigned(action)+1);
        else rs232.println("ERR NO_VALUES");
        return;
    }
    if (result.status != 0 || result.count > 22) {
        if (all) rs232.printf("ERR RULE=%u ACTION=%u ACTION_RESPONSE\r\n", unsigned(rule)+1, unsigned(action)+1);
        else rs232.println("ERR ACTION_RESPONSE");
        return;
    }
    rs232.printf("OK RULE=%u ACTION=%u TYPE=%u COUNT=%u",
                   static_cast<unsigned>(rule) + 1,
                   static_cast<unsigned>(action) + 1,
                   static_cast<unsigned>(result.type),
                   static_cast<unsigned>(result.count));
    for (uint8_t i = 0; i < result.count; ++i) {
        rs232.printf(" V%u=%lld", static_cast<unsigned>(result.items[i].id),
                       static_cast<long long>(result.items[i].value));
    }
    rs232.print("\r\n");
}

void handleAction() {
    const char *p = line + 11;
    uint8_t rule, action;
    if (!parseActionIndex(p, rule) || *p != ' ') {
        rs232.println("ERR INVALID_ACTION");
        return;
    }
    ++p;
    if (!parseActionIndex(p, action) || *p != '\0') {
        rs232.println("ERR INVALID_ACTION");
        return;
    }
    printAction(rule, action, false);
}

uint8_t allCounts[256];
size_t allRules = 0, allRule = 0, allAction = 0;
bool allPending = false;

void handleRules(bool all) {
    size_t count = 0;
    if (!DeviceApi::readRules(allCounts, sizeof(allCounts), count)) {
        rs232.println("ERR RULES_UNAVAILABLE");
        return;
    }
    rs232.printf("OK RULES=%u", static_cast<unsigned>(count));
    if (!all) {
        for (size_t r = 0; r < count; ++r)
            rs232.printf(" R%u=%u", unsigned(r)+1, unsigned(allCounts[r]));
    }
    rs232.print("\r\n");
    if (all) { allRules = count; allRule = allAction = 0; allPending = true; }
}

void serviceAll() {
    while (allRule < allRules && allAction >= allCounts[allRule]) {
        ++allRule; allAction = 0;
    }
    if (allRule == allRules) {
        rs232.println("END"); allPending = false; return;
    }
    printAction(static_cast<uint8_t>(allRule), static_cast<uint8_t>(allAction++), true);
}

void handleEvents() {
    const char *p = line + 11;
    uint32_t cursor = 0;
    if (*p < '0' || *p > '9') {
        rs232.println("ERR INVALID_CURSOR");
        return;
    }
    while (*p >= '0' && *p <= '9') {
        const uint32_t digit = static_cast<uint32_t>(*p++ - '0');
        if (cursor > (UINT32_MAX - digit) / 10U) {
            rs232.println("ERR INVALID_CURSOR");
            return;
        }
        cursor = cursor * 10U + digit;
    }
    if (*p != '\0') {
        rs232.println("ERR INVALID_CURSOR");
        return;
    }
    DeviceApi::IoEventBatch batch{};
    if (!DeviceApi::readEvents(cursor, batch) || batch.count > 10) {
        rs232.println("ERR EVENTS_UNAVAILABLE");
        return;
    }
    rs232.printf("OK FIRST=%lu COUNT=%u LOST=%u\r\n",
                   static_cast<unsigned long>(batch.first),
                   static_cast<unsigned>(batch.count),
                   static_cast<unsigned>(batch.lost));
    for (uint8_t i = 0; i < batch.count; ++i) {
        const auto &e = batch.records[i];
        rs232.printf("EVENT=%lu TIME_MS=%llu IN=0x%08lX OUT=0x%08lX\r\n",
                       static_cast<unsigned long>(batch.first + i),
                       static_cast<unsigned long long>(e.ms),
                       static_cast<unsigned long>(e.inputs),
                       static_cast<unsigned long>(e.outputs));
    }
    rs232.printf("END NEXT=%lu\r\n",
                   static_cast<unsigned long>(batch.first + batch.count));
}

// Program readback uses the shared Device API snapshot (no extra program buffer).
void handleProgramInfo() {
    uint32_t size = 0, crc = 0;
    if (!DeviceApi::programInfo(DeviceAccess::Channel::Serial, size, crc)) {
        rs232.println("ERR PROGRAM_UNAVAILABLE");
        return;
    }
    rs232.printf("OK SIZE=%lu CRC=%08lX\r\n",
                   static_cast<unsigned long>(size), static_cast<unsigned long>(crc));
}

void handleProgramData() {
    const char *p = line + 17;
    uint32_t offset = 0;
    if (*p < '0' || *p > '9') {
        rs232.println("ERR INVALID_OFFSET"); return;
    }
    while (*p >= '0' && *p <= '9') {
        const uint32_t digit = static_cast<uint32_t>(*p++ - '0');
        if (offset > (UINT32_MAX - digit) / 10U) {
            rs232.println("ERR INVALID_OFFSET"); return;
        }
        offset = offset * 10U + digit;
    }
    if (*p != '\0') { rs232.println("ERR INVALID_OFFSET"); return; }
    uint8_t data[200];
    const size_t count = DeviceApi::programChunk(DeviceAccess::Channel::Serial,
                                                  offset, data, sizeof(data));
    if (!count || count > sizeof(data)) {
        rs232.println("ERR PROGRAM_DATA_UNAVAILABLE"); return;
    }
    char hex[401];
    constexpr char digits[] = "0123456789ABCDEF";
    for (size_t i = 0; i < count; ++i) {
        hex[2*i] = digits[data[i] >> 4];
        hex[2*i+1] = digits[data[i] & 15];
    }
    hex[2*count] = '\0';
    rs232.printf("OK OFFSET=%lu COUNT=%u DATA=%s\r\n",
                   static_cast<unsigned long>(offset), static_cast<unsigned>(count), hex);
}

// Applied stream state; only the serial loop owns cursors.
bool eventStreaming = false;
uint32_t ioCursor = 0;
uint64_t functionCursor = 0;
uint64_t systemCursor = 0;
uint8_t streamTurn = 0;
constexpr uint32_t kStreamPeriodMs = 100;
uint32_t lastStreamMs = 0;
constexpr uint8_t kStreamMaxLines = 10;
uint8_t streamLines = 0;

bool sendEventLine(const char *text, int n) {
    if (n <= 0 || n >= 128 || rs232.availableForWrite() < n) return false;
    return rs232.write(reinterpret_cast<const uint8_t *>(text), static_cast<size_t>(n)) == static_cast<size_t>(n);
}

bool serviceIoEvent() {
    DeviceApi::IoEventBatch batch{};
    if (!DeviceApi::readEvents(ioCursor, batch)) return false;
    char text[128];
    if (batch.lost) {
        DeviceApi::IoEventBatch latest{};
        if (!DeviceApi::readEvents(0, latest)) return false;
        batch.first = latest.first;
        int n = snprintf(text, sizeof(text), "EVT LOST IO NEXT=%lu\r\n", (unsigned long)batch.first);
        if (!sendEventLine(text, n)) return false;
        ioCursor = batch.first;
        return true;
    }
    if (!batch.count) return false;
    const auto &e = batch.records[0];
    int n = snprintf(text, sizeof(text), "EVT IO SEQ=%lu MS=%llu IN=%08lX OUT=%08lX\r\n",
        (unsigned long)batch.first, (unsigned long long)e.ms,
        (unsigned long)e.inputs, (unsigned long)e.outputs);
    if (!sendEventLine(text, n)) return false;
    ioCursor = batch.first + 1;
    return true;
}

const char *eventName(LynraEventType type) {
    switch (type) {
    case LYNRA_EVENT_WAIT_START: return "WAIT_START";
    case LYNRA_EVENT_WAIT_DONE: return "WAIT_DONE";
    case LYNRA_EVENT_WAIT_CANCEL: return "WAIT_CANCEL";
    case LYNRA_EVENT_COUNTER_CHANGED: return "COUNTER_CHANGED";
    case LYNRA_EVENT_TIMER_START: return "TIMER_START";
    case LYNRA_EVENT_TIMER_RETRIGGER: return "TIMER_RETRIGGER";
    case LYNRA_EVENT_TIMER_DONE: return "TIMER_DONE";
    case LYNRA_EVENT_TIMER_CANCEL: return "TIMER_CANCEL";
    case LYNRA_EVENT_TIMER_RESET: return "TIMER_RESET";
    case LYNRA_EVENT_TIMER_PHASE: return "TIMER_PHASE";
    case LYNRA_EVENT_TIMER_PAUSE: return "TIMER_PAUSE";
    case LYNRA_EVENT_TIMER_RESUME: return "TIMER_RESUME";
    case LYNRA_EVENT_TIMER_PERMANENT: return "TIMER_PERMANENT";
    case LYNRA_EVENT_THRESHOLD_CHANGED: return "THRESHOLD_CHANGED";
    case LYNRA_EVENT_THRESHOLD_INVALID: return "THRESHOLD_INVALID";
    default: return "UNKNOWN";
    }
}

bool serviceFunctionEvent() {
    PlcFunctionEventBatch batch{};
    if (!plcReadFunctionEvents(functionCursor, batch, true)) return false;
    char text[128];
    if (batch.lost) {
        int n = snprintf(text, sizeof(text), "EVT LOST FN NEXT=%llu\r\n", (unsigned long long)batch.first);
        if (!sendEventLine(text, n)) return false;
        functionCursor = batch.first;
        return true;
    }
    if (!batch.count) { functionCursor = batch.next; return false; }
    const auto &r = batch.records[0];
    const auto &e = r.event;
    int n = snprintf(text, sizeof(text), "EVT FN S=%llu T=%llu P=%lu R=%u A=%u %s V=%lld\r\n",
        (unsigned long long)batch.first, (unsigned long long)e.time_ms,
        (unsigned long)r.programRevision, unsigned(e.rule_index)+1, unsigned(e.action_index)+1,
        eventName(e.type), (long long)e.value);
    if (!sendEventLine(text, n)) return false;
    functionCursor = batch.first + 1;
    return true;
}

bool serviceSystemEvent() {
    PlcSystemEventBatch batch{};
    if (!plcReadSystemEvents(systemCursor, batch, true)) return false;
    char text[128];
    if (batch.lost) {
        int n = snprintf(text, sizeof(text), "EVT LOST SYS NEXT=%llu\r\n", (unsigned long long)batch.first);
        if (!sendEventLine(text, n)) return false;
        systemCursor = batch.first;
        return true;
    }
    if (!batch.count) { systemCursor = batch.next; return false; }
    const auto &e = batch.records[0];
    int n;
    if (e.type == PlcSystemEventType::State) {
        const char *state = e.value == 0 ? "STOP" : e.value == 1 ? "PROGRAMMING" : e.value == 2 ? "RUN" : e.value == 3 ? "TEST" : "UNKNOWN";
        n = snprintf(text, sizeof(text), "EVT SYS SEQ=%llu MS=%llu STATE=%s\r\n",
            (unsigned long long)batch.first, (unsigned long long)e.ms, state);
    } else {
        const char *key = e.type == PlcSystemEventType::Manual ? "MANUAL" : "PROGRAM_REV";
        n = snprintf(text, sizeof(text), "EVT SYS SEQ=%llu MS=%llu %s=%lu\r\n",
            (unsigned long long)batch.first, (unsigned long long)e.ms, key, (unsigned long)e.value);
    }
    if (!sendEventLine(text, n)) return false;
    systemCursor = batch.first + 1;
    return true;
}

void serviceEventStream() {
    if (!eventStreaming || length || invalid || rs232.available() > 0) return;
    const uint32_t now = millis();
    if (uint32_t(now - lastStreamMs) >= kStreamPeriodMs) {
        lastStreamMs = now;
        streamLines = 0;
    }
    if (streamLines >= kStreamMaxLines) return;
    for (uint8_t i = 0; i < 3; ++i) {
        const uint8_t turn = (streamTurn + i) % 3;
        const bool sent = turn == 0 ? serviceIoEvent() : turn == 1 ? serviceFunctionEvent() : serviceSystemEvent();
        if (sent) { ++streamLines; streamTurn = (turn + 1) % 3; return; }
    }
}

void syncEventStream() {
    const bool enabled = DeviceApi::readRs232Events();
    if (enabled != eventStreaming) {
            if (!plcSetFunctionEventCapture(enabled)) return;
            eventStreaming = enabled;
            ioCursor = 0;
            functionCursor = 0;
            systemCursor = 0;
            streamTurn = 0;
            lastStreamMs = millis();
            streamLines = 0;
            if (enabled) {
                PlcFunctionEventBatch batch{};
                if (plcReadFunctionEvents(0, batch)) functionCursor = batch.first;
                PlcSystemEventBatch sys{};
                if (plcReadSystemEvents(0, sys)) systemCursor = sys.first;
            }
        }
}

// RTC provisioning commands share the existing device-access lock.
// No wall-clock change or configuration is permitted while PLC is running.
bool parseRtcInteger(const char *&p, int32_t &out) {
    if (!(*p == '-' || (*p >= '0' && *p <= '9'))) return false;
    char *end = nullptr;
    errno = 0;
    const long long n = strtoll(p, &end, 10);
    if (errno == ERANGE || end == p || n < INT32_MIN || n > INT32_MAX) return false;
    p = end; out = static_cast<int32_t>(n); return true;
}
void printRtc() {
    const auto clock = RtcService::snapshot();
    const auto settings = RtcService::settings();
    const unsigned sec = clock.now.second_of_day;
    rs232.printf("OK RTC_VALID=%u DATE=%04u-%02u-%02u TIME=%02u:%02u:%02u OFFSET=%ld LOCATION=%u LAT_E6=%ld LON_E6=%ld\r\n",
        unsigned(clock.now.valid), unsigned(clock.now.date.year), unsigned(clock.now.date.month),
        unsigned(clock.now.date.day), sec/3600, sec/60%60, sec%60,
        (long)settings.utcOffsetMinutes, unsigned(settings.locationValid),
        (long)settings.latitudeE6, (long)settings.longitudeE6);
}
void setRtcConfig(const char *p, bool withLocation) {
    int32_t offset, lat=0, lon=0;
    if (!parseRtcInteger(p,offset) ||
        (withLocation && (*p!=' ' || !parseRtcInteger(++p,lat) ||
                         *p!=' ' || !parseRtcInteger(++p,lon))) || *p!='\0') {
        rs232.println("ERR RTC_FORMAT"); return;
    }
    if (!DeviceAccess::take(pdMS_TO_TICKS(1000))) {
        rs232.println("ERR RTC_BUSY"); return;
    }
    bool ok = false;
    if (DeviceAccess::currentLock()==DeviceAccess::Lock::None &&
        DeviceApi::getState()==0 && DeviceAccess::manualOwner()==DeviceAccess::Channel::None) {
        auto settings = RtcService::settings();
        settings.utcOffsetMinutes=offset;
        if (withLocation) {
            settings.latitudeE6=lat; settings.longitudeE6=lon; settings.locationValid=1;
        }
        ok = RtcService::saveSettings(settings);
    }
    DeviceAccess::give();
    rs232.println(ok ? "OK" : "ERR RTC_CONFIG_REJECTED");
}
void handleCommand() {
    if (strcmp(line, "GET RTC") == 0) {
        printRtc();
    } else if (strncmp(line, "SET RTC CONFIG ", 15) == 0) {
        setRtcConfig(line+15,true);
    } else if (strncmp(line, "SET RTC OFFSET ", 15) == 0) {
        setRtcConfig(line+15,false);
    } else if (strcmp(line, "GET STREAM") == 0) {
        rs232.println(DeviceApi::readRs232Events() ? "OK STREAM=ON" : "OK STREAM=OFF");
    } else if (strcmp(line, "STREAM ON") == 0 || strcmp(line, "STREAM OFF") == 0) {
        const bool enabled = strcmp(line, "STREAM ON") == 0;
        if (!DeviceApi::setRs232Events(DeviceAccess::Channel::Serial, enabled)) {
            rs232.println("ERR STREAM_UNAVAILABLE"); return;
        }
        syncEventStream();
        rs232.println(enabled ? "OK STREAM=ON" : "OK STREAM=OFF");
    } else if (strcmp(line, "GET HARDWARE") == 0) {
        const auto& id=DeviceIdentity_Get();
        rs232.printf("OK PCB=%s REV=%s PROFILE=%lu PRODUCTION=%lu DI=%u DO=%u AI=%u AO=%u RS232=%u RS485=%u BLE=%u WIFI=%u RTC=%u\r\n",
            id.pcbId,id.pcbRevision,(unsigned long)id.hardwareProfile,(unsigned long)id.productionTime,
            unsigned(id.di),unsigned(id.dout),unsigned(id.ai),unsigned(id.ao),unsigned(id.rs232),unsigned(id.rs485),unsigned(id.ble),unsigned(id.wifi),unsigned(id.rtc));
    } else if (strcmp(line, "GET INFO") == 0) {
        DeviceApi::DeviceInfo info{};
        if (!DeviceApi::readInfo(info)) {
            rs232.println("ERR INFO_UNAVAILABLE");
            return;
        }
        rs232.printf("OK MODEL=%s SERIAL=%s FW=%s HW=%s DEVICE_ID=%02X%02X%02X%02X%02X%02X INPUTS=%u OUTPUTS=%u\r\n",
                       info.model, info.serial, info.firmware, info.hardware,
                       unsigned(info.deviceId[0]), unsigned(info.deviceId[1]),
                       unsigned(info.deviceId[2]), unsigned(info.deviceId[3]),
                       unsigned(info.deviceId[4]), unsigned(info.deviceId[5]),
                       unsigned(info.inputs), unsigned(info.outputs));
    } else if (strcmp(line, "GET PAIRING CODE") == 0) {
				char code[20] = {};

				if (!DeviceApi::readPairingCode(code, sizeof(code))) {
						rs232.println("ERR PAIRING_CODE_UNAVAILABLE");
						return;
				}

				rs232.printf("OK PAIRING_CODE=%s\r\n", code);

		} else if (strcmp(line, "GET PROGRAM INFO") == 0) {
        handleProgramInfo();
    } else if (strncmp(line, "GET PROGRAM DATA ", 17) == 0) {
        handleProgramData();
    } else if (strcmp(line, "GET PROGRAM DATA") == 0) {
        rs232.println("ERR INVALID_OFFSET");
    } else if (strcmp(line, "GET STATE") == 0) {
        const uint8_t state = DeviceApi::getState();
        switch (state) {
            case 0: rs232.println("OK STATE=STOP"); break;
            case 1: rs232.println("OK STATE=PROGRAMMING"); break;
            case 2: rs232.println("OK STATE=RUN"); break;
            case 3: rs232.println("OK STATE=TEST"); break;
            default: rs232.println("ERR STATE"); break;
        }
    } else if (strcmp(line, "GET IO") == 0) {
        DeviceApi::IoSnapshot io{};
        if (!DeviceApi::readIo(io)) {
            rs232.println("ERR IO_UNAVAILABLE");
            return;
        }
        rs232.printf("OK IN=0x%08lX OUT=0x%08lX MANUAL=%u TIME_MS=%llu\r\n",
                       static_cast<unsigned long>(io.inputs),
                       static_cast<unsigned long>(io.outputs),
                       static_cast<unsigned>(io.manual),
                       static_cast<unsigned long long>(io.timeMs));
    } else if (strncmp(line, "GET EVENTS ", 11) == 0) {
        handleEvents();
    } else if (strcmp(line, "GET EVENTS") == 0) {
        rs232.println("ERR INVALID_CURSOR");
    } else if (strcmp(line, "GET RULES") == 0) {
        handleRules(false);
    } else if (strcmp(line, "GET ACTION ALL") == 0) {
        handleRules(true);
    } else if (strncmp(line, "GET ACTION ", 11) == 0) {
        handleAction();
    } else if (strcmp(line, "GET ACTION") == 0) {
        rs232.println("ERR INVALID_ACTION");
    } else if (strcmp(line, "RUN") == 0) {
        rs232.println(DeviceApi::run(DeviceAccess::Channel::Serial) ? "OK" : "ERR RUN_REJECTED");
    } else if (strcmp(line, "STOP") == 0) {
        rs232.println(DeviceApi::stop(DeviceAccess::Channel::Serial) ? "OK" : "ERR STOP_REJECTED");
    } else if (strcmp(line, "MANUAL ON") == 0 || strcmp(line, "MANUAL OFF") == 0) {
        const bool enabled = strcmp(line, "MANUAL ON") == 0;
        rs232.println(DeviceApi::setManualMode(DeviceAccess::Channel::Serial, enabled) ? "OK" : "ERR MANUAL_REJECTED");
    } else if (strncmp(line, "SET I", 5) == 0) {
        if (strlen(line) != 8 || line[5] < '1' || line[5] > '4' || line[6] != ' ' || (line[7] != '0' && line[7] != '1')) {
            rs232.println("ERR INVALID_INPUT");
            return;
        }
        rs232.println(DeviceApi::setInput(DeviceAccess::Channel::Serial, static_cast<uint8_t>(line[5] - '1'), line[7] == '1') ? "OK" : "ERR INPUT_REJECTED");
    } else if (strncmp(line, "SET Q", 5) == 0) {
        if (strlen(line) != 8 || line[5] < '1' || line[5] > '4' || line[6] != ' ' || (line[7] != '0' && line[7] != '1')) {
            rs232.println("ERR INVALID_OUTPUT");
            return;
        }
        rs232.println(DeviceApi::setOutput(DeviceAccess::Channel::Serial, static_cast<uint8_t>(line[5] - '1'), line[7] == '1') ? "OK" : "ERR OUTPUT_REJECTED");
    } else {
        rs232.println("ERR UNKNOWN_COMMAND");
    }
}
}

void serialInterfaceInit() {
    rs232.begin(115200, SERIAL_8N1, BoardPins::rs232Rx, BoardPins::rs232Tx);
    syncEventStream();
}

void serialInterfaceLoop() {
    syncEventStream();
    if (allPending) { serviceAll(); return; }
    for (size_t i = 0; i < kRxBudget && rs232.available() > 0; ++i) {
        const int c = rs232.read();
        if (c < 0) break;
        if (c == '\r' || c == '\n') {
            if (invalid) rs232.println("ERR INVALID_LINE");
            else if (length != 0) {
                line[length] = '\0';
                handleCommand();
            }
            length = 0;
            invalid = false;
            if (allPending) break;
        } else if (!invalid) {
            if (c < 32 || c > 126 || length >= kLineSize - 1) invalid = true;
            else line[length++] = static_cast<char>(c);
        }
    }
    if (!allPending) serviceEventStream();
}
