#include "display_config.h"
#include "lynra_PLC_engine.h"
#include <Preferences.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace DisplayConfig {
namespace {
constexpr char ns[] = "display";
constexpr char key[] = "config";
constexpr uint8_t magic[] = {'L','D','C','F'};
SemaphoreHandle_t mutex = nullptr;
Config current{};
uint32_t generation = 0;
bool persisted = false;

bool supportedString(const char *s, size_t cap, size_t maxGlyphs) {
    size_t pos = 0, count = 0;
    while (pos < cap) {
        if (!s[pos]) return true;
        if (static_cast<unsigned char>(s[pos]) >= 128 && pos + 1 >= cap) return false;
        const size_t n = st7735_utf8_char_size(s + pos);
        if (!n || ++count > maxGlyphs) return false;
        pos += n;
    }
    return false;
}
void put16(uint8_t *p, uint16_t value) { p[0] = uint8_t(value); p[1] = uint8_t(value >> 8); }
uint16_t get16(const uint8_t *p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
void encodeString(uint8_t *p, const char *s) { memcpy(p, s, strlen(s)); } // output already zero

// GCC 8.4 Xtensa compatibility: assign explicitly instead of braced
// aggregate assignment involving embedded character arrays.
template<size_t TitleSize, size_t UnitSize>
void setDefaultField(Field &f, uint8_t rule, LynraActionType actionType,
                     LynraFieldId fieldId, Format format, uint8_t decimals,
                     uint8_t fontSize, uint16_t color,
                     const char (&title)[TitleSize], const char (&unit)[UnitSize]) {
    static_assert(TitleSize <= LYNRA_TITLE_CAP, "Default title too long");
    static_assert(UnitSize <= LYNRA_UNIT_CAP, "Default unit too long");
    f.rule = rule;
    f.action = 1;
    f.actionType = static_cast<uint8_t>(actionType);
    f.fieldId = static_cast<uint8_t>(fieldId);
    f.format = format;
    f.decimals = decimals;
    f.fontSize = fontSize;
    f.color = color;
    memcpy(f.title, title, TitleSize);
    memcpy(f.unit, unit, UnitSize);
}
}

void defaults(Config &out) {
    out = {};
    out.policy = Policy::Mix;
    out.rotation = 0;
    out.layout = 3;
    out.standardSeconds = 1;
    out.customSeconds = 2;
    setDefaultField(out.fields[0], 1, LYNRA_COUNTER_UP_DOWN, LYNRA_FIELD_COUNTER_VALUE, Format::Integer, 0, 3, 0x07E0, "ÜRETİM", "ADET");
    setDefaultField(out.fields[1], 2, LYNRA_TIMER_STOPWATCH, LYNRA_FIELD_ELAPSED_MS, Format::Seconds, 1, 2, 0x07FF, "SÜRE", "SN");
    setDefaultField(out.fields[2], 3, LYNRA_COUNTER_HOURS, LYNRA_FIELD_HOURS_TOTAL_MS, Format::Hours, 3, 2, 0xFFE0, "ÇALIŞMA", "SAAT");
}

bool validate(const Config &c) {
    if (static_cast<unsigned>(c.policy) > static_cast<unsigned>(Policy::Mix) ||
        c.rotation > 3 || c.layout < 1 || c.layout > LYNRA_FIELD_COUNT ||
        c.standardSeconds < 1 || c.standardSeconds > MaxSeconds ||
        c.customSeconds < 1 || c.customSeconds > MaxSeconds) return false;
    for (uint8_t i = 0; i < c.layout; ++i) {
        const auto &f = c.fields[i];
        if (!f.rule || f.rule > LYNRA_PLC_MAX_RULES || !f.action || f.action > LYNRA_PLC_MAX_ACTIONS ||
            f.actionType < LYNRA_TIMER_ON_OFF_DELAY || f.actionType > LYNRA_OUTPUT_TOGGLE ||
            f.fieldId > LYNRA_FIELD_VIRTUAL_START ||
            static_cast<unsigned>(f.format) > static_cast<unsigned>(Format::Boolean) ||
            f.decimals > 6 || !f.fontSize || f.fontSize > 3 ||
            ((f.format == Format::Integer || f.format == Format::Boolean) && f.decimals != 0) ||
            !supportedString(f.title, sizeof f.title, LYNRA_TITLE_MAX) ||
            !supportedString(f.unit, sizeof f.unit, LYNRA_UNIT_MAX)) return false;
    }
    return true;
}

bool encode(const Config &c, uint8_t *bytes, size_t size) {
    if (!bytes || size != RecordBytes || !validate(c)) return false;
    memset(bytes, 0, size);
    memcpy(bytes, magic, sizeof magic);
    bytes[4] = Version;
    bytes[5] = static_cast<uint8_t>(c.policy);
    bytes[6] = c.rotation;
    bytes[7] = c.layout;
    put16(bytes + 8, c.standardSeconds);
    put16(bytes + 10, c.customSeconds);
    for (uint8_t i = 0; i < c.layout; ++i) {
        const auto &f = c.fields[i];
        uint8_t *p = bytes + HeaderBytes + i * FieldBytes;
        p[0] = f.rule; p[1] = f.action; p[2] = f.actionType; p[3] = f.fieldId;
        p[4] = static_cast<uint8_t>(f.format); p[5] = f.decimals; p[6] = f.fontSize;
        put16(p + 7, f.color);
        encodeString(p + 9, f.title);
        encodeString(p + 9 + LYNRA_TITLE_CAP, f.unit);
    }
    return true;
}

bool decode(const uint8_t *bytes, size_t size, Config &out) {
    if (!bytes || size != RecordBytes || memcmp(bytes, magic, sizeof magic) ||
        bytes[4] != Version || bytes[7] < 1 || bytes[7] > LYNRA_FIELD_COUNT) return false;
    Config c{};
    c.policy = static_cast<Policy>(bytes[5]); c.rotation = bytes[6]; c.layout = bytes[7];
    c.standardSeconds = get16(bytes + 8); c.customSeconds = get16(bytes + 10);
    for (uint8_t i = 0; i < c.layout; ++i) {
        const uint8_t *p = bytes + HeaderBytes + i * FieldBytes;
        auto &f = c.fields[i];
        f.rule = p[0]; f.action = p[1]; f.actionType = p[2]; f.fieldId = p[3];
        f.format = static_cast<Format>(p[4]); f.decimals = p[5]; f.fontSize = p[6];
        f.color = get16(p + 7);
        memcpy(f.title, p + 9, sizeof f.title);
        memcpy(f.unit, p + 9 + LYNRA_TITLE_CAP, sizeof f.unit);
    }
    if (!validate(c)) return false;
    // Reject noncanonical bytes, including garbage after a NUL or inactive fields.
    uint8_t canonical[RecordBytes];
    if (!encode(c, canonical, sizeof canonical) || memcmp(bytes, canonical, size)) return false;
    out = c;
    return true;
}

LoadResult init() {
    if (mutex) return LoadResult::StorageError; // boot-only
    mutex = xSemaphoreCreateMutex();
    if (!mutex) return LoadResult::StorageError;
    defaults(current);
    generation = 1;
    persisted = false;
    Preferences prefs;
    // RW open permits creating the (separate) namespace on first use.
    if (!prefs.begin(ns, false)) return LoadResult::StorageError;
    if (!prefs.isKey(key)) { prefs.end(); return LoadResult::Missing; }
    uint8_t raw[RecordBytes];
    const bool sizeOk = prefs.getBytesLength(key) == sizeof raw;
    const bool readOk = sizeOk && prefs.getBytes(key, raw, sizeof raw) == sizeof raw;
    prefs.end();
    if (!sizeOk) return LoadResult::Invalid;
    if (!readOk) return LoadResult::StorageError;
    Config loaded{};
    if (!decode(raw, sizeof raw, loaded)) return LoadResult::Invalid;
    current = loaded;
    persisted = true;
    return LoadResult::Loaded;
}

bool read(Config &out, uint32_t &revision) {
    if (!mutex || xSemaphoreTake(mutex, 0) != pdTRUE) return false;
    out = current;
    revision = generation;
    xSemaphoreGive(mutex);
    return true;
}

namespace {
SaveResult saveInternal(const Config &config, bool checkRevision, uint32_t expectedRevision,
                        uint32_t &resultRevision) {
    uint8_t raw[RecordBytes];
    if (!encode(config, raw, sizeof raw)) return SaveResult::Invalid;
    Config canonical{};
    if (!decode(raw, sizeof raw, canonical)) return SaveResult::Invalid;
    if (!mutex || xSemaphoreTake(mutex, pdMS_TO_TICKS(1000)) != pdTRUE)
        return SaveResult::Busy;
    resultRevision = generation;
    if (checkRevision && generation != expectedRevision) {
        xSemaphoreGive(mutex); return SaveResult::Conflict;
    }
    uint8_t previous[RecordBytes];
    const bool same = encode(current, previous, sizeof previous) && !memcmp(raw, previous, sizeof raw);
    if (persisted && same) { xSemaphoreGive(mutex); return SaveResult::Ok; }

    Preferences prefs;
    bool ok = false;
    if (prefs.begin(ns, false)) {
        ok = prefs.putBytes(key, raw, sizeof raw) == sizeof raw;
        prefs.end();
    }
    if (ok) {
        current = canonical;
        persisted = true;
        if (!same) ++generation;
        resultRevision = generation;
    }
    xSemaphoreGive(mutex);
    return ok ? SaveResult::Ok : SaveResult::StorageError;
}
}
bool save(const Config &config) {
    uint32_t revision = 0;
    return saveInternal(config, false, 0, revision) == SaveResult::Ok;
}
SaveResult saveIfRevision(const Config &config, uint32_t expectedRevision, uint32_t &resultRevision) {
    resultRevision = 0;
    return saveInternal(config, true, expectedRevision, resultRevision);
}
}
