#pragma once
#include <stddef.h>
#include <stdint.h>
#include <esp_err.h>

namespace FirmwareUpdate {
// Manifest: size LE32, version LE32, target byte, profile count byte,
// 16 sorted unique LE32 profile IDs (unused slots zero), SHA256[32], R||S[64].
constexpr size_t kMaxProfiles = 16;
constexpr size_t kHashOffset = 10 + 4*kMaxProfiles;
constexpr size_t kSignedSize = kHashOffset + 32;
constexpr size_t kManifestSize = kSignedSize + 64;
static_assert(kManifestSize <= 204, "BLE manifest capacity");
esp_err_t validateManifest(const uint8_t* manifest, size_t length);
esp_err_t begin(const uint8_t* manifest, size_t length);
bool matchesManifest(const uint8_t* manifest, size_t length);
esp_err_t write(size_t offset, const uint8_t* data, size_t length);
esp_err_t finish();
void abort();
bool active();
size_t received();
}
