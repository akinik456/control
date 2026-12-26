#pragma once
#include "lynra_display.h"
#include <stddef.h>
#include <stdint.h>

namespace DisplayConfig {
enum class Policy : uint8_t { Standard = 0, Custom = 1, Mix = 2 };
// Engine diagnostic values are signed 64-bit integers; time values are ms.
enum class Format : uint8_t { Integer = 0, Seconds = 1, Minutes = 2, Hours = 3, Boolean = 4 };

struct Field {
    uint8_t rule, action; // one-based
    uint8_t actionType, fieldId; // existing motor API numeric IDs
    Format format;
    uint8_t decimals, fontSize;
    uint16_t color; // RGB565
    char title[LYNRA_TITLE_CAP];
    char unit[LYNRA_UNIT_CAP];
};
struct Config {
    Policy policy;
    uint8_t rotation, layout; // 0..3; 1..4
    uint16_t standardSeconds, customSeconds;
    Field fields[LYNRA_FIELD_COUNT];
};
enum class LoadResult : uint8_t { Loaded, Missing, Invalid, StorageError };
constexpr uint16_t MaxSeconds = 3600;
constexpr uint8_t Version = 1;
// Header: magic(4), version, policy, rotation, layout, 2 x u16 durations.
// Field: 7 x u8, u16 color, zero-padded UTF-8 title and unit.
constexpr size_t HeaderBytes = 12;
constexpr size_t FieldBytes = 9 + LYNRA_TITLE_CAP + LYNRA_UNIT_CAP;
constexpr size_t RecordBytes = HeaderBytes + LYNRA_FIELD_COUNT * FieldBytes;
void defaults(Config &out);
bool validate(const Config &config);
bool encode(const Config &config, uint8_t *bytes, size_t size);
bool decode(const uint8_t *bytes, size_t size, Config &out);
// Call once in setup before starting the display task.
LoadResult init();
// Read a consistent snapshot and its RAM revision (nonblocking).
bool read(Config &out, uint32_t &revision);
// Save only when changed (or no valid persistent record exists).
// RAM revision changes only after a successful write. No display/engine calls.
bool save(const Config &config);
enum class SaveResult : uint8_t { Ok, Invalid, Conflict, Busy, StorageError };
// Compare expected RAM revision under the same mutex as the NVS write.
SaveResult saveIfRevision(const Config &config, uint32_t expectedRevision, uint32_t &resultRevision);
}
