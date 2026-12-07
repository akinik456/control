#include "firmware_update.h"
#include <esp_ota_ops.h>
#include "device_config.h"
#include "hardware_profile.h"
#include "firmware_public_key.h"
#include "sdkconfig.h"
#include <mbedtls/sha256.h>
#include <mbedtls/ecdsa.h>
#include <string.h>

// Call from one serialized execution context only.
// Signed manifest and flash readback verification before activation.
namespace FirmwareUpdate {
namespace {
const esp_partition_t* target = nullptr;
esp_ota_handle_t handle = 0;
size_t expected = 0;
size_t written = 0;
bool opened = false;
uint8_t accepted[kManifestSize] = {};
uint32_t u32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1])<<8) | (uint32_t(p[2])<<16) | (uint32_t(p[3])<<24);
}

void clear() {
    target = nullptr;
    handle = 0;
    expected = written = 0;
    opened = false;
    memset(accepted,0,sizeof(accepted));
}
}

bool active() { return opened; }
size_t received() { return written; }

esp_err_t validateManifest(const uint8_t* m, size_t length) {
    if (!DeviceConfig::hardwareReady()) return ESP_ERR_INVALID_STATE;
    if (!m || length != kManifestSize) return ESP_ERR_INVALID_ARG;
#if defined(CONFIG_IDF_TARGET_ESP32S3)
    constexpr uint8_t targetId=2;
#elif defined(CONFIG_IDF_TARGET_ESP32)
    constexpr uint8_t targetId=1;
#else
#error Unsupported firmware target
#endif
    const auto* profile = HardwareProfile::selected();
    if (!profile || m[8] != targetId || m[9] == 0 || m[9] > kMaxProfiles)
        return ESP_ERR_INVALID_ARG;
    bool compatible = false;
    uint32_t previous = 0;
    for (size_t i = 0; i < kMaxProfiles; ++i) {
        const uint32_t id = u32(m + 10 + 4*i);
        if (i < m[9]) {
            if (!id || id <= previous) return ESP_ERR_INVALID_ARG;
            previous = id;
            compatible |= id == profile->id;
        } else if (id) return ESP_ERR_INVALID_ARG;
    }
    if (!compatible) return ESP_ERR_INVALID_ARG;
    if (u32(m+4)>0xFFFFFFu || u32(m+4)<=DeviceConfig::kFirmwareVersionCode)
        return ESP_ERR_INVALID_ARG;
    const auto* p=esp_ota_get_next_update_partition(nullptr);
    if (!p || !u32(m) || u32(m)>p->size) return ESP_ERR_INVALID_SIZE;
    // Signature covers domain prefix and all kSignedSize manifest bytes preceding R||S.
    constexpr char domain[]="LYNRACONTROL|FW|PROFILE|";
    uint8_t message[sizeof(domain)-1+kSignedSize];
    memcpy(message,domain,sizeof(domain)-1);
    memcpy(message+sizeof(domain)-1,m,kSignedSize);
    uint8_t digest[32];
    if (mbedtls_sha256_ret(message,sizeof(message),digest,0)) return ESP_FAIL;
    mbedtls_ecp_group group; mbedtls_ecp_point q; mbedtls_mpi r,s;
    mbedtls_ecp_group_init(&group); mbedtls_ecp_point_init(&q);
    mbedtls_mpi_init(&r); mbedtls_mpi_init(&s);
    int rc=mbedtls_ecp_group_load(&group,MBEDTLS_ECP_DP_SECP256R1);
    if (!rc) rc=mbedtls_mpi_read_binary(&q.X,FirmwarePublicKey::X,32);
    if (!rc) rc=mbedtls_mpi_read_binary(&q.Y,FirmwarePublicKey::Y,32);
    if (!rc) rc=mbedtls_mpi_lset(&q.Z,1);
    if (!rc) rc=mbedtls_ecp_check_pubkey(&group,&q);
    if (!rc) rc=mbedtls_mpi_read_binary(&r,m+kSignedSize,32);
    if (!rc) rc=mbedtls_mpi_read_binary(&s,m+kSignedSize+32,32);
    if (!rc) rc=mbedtls_ecdsa_verify(&group,digest,32,&q,&r,&s);
    mbedtls_mpi_free(&s); mbedtls_mpi_free(&r);
    mbedtls_ecp_point_free(&q); mbedtls_ecp_group_free(&group);
    return rc ? ESP_ERR_INVALID_CRC : ESP_OK;
}
bool matchesManifest(const uint8_t* m,size_t length) {
    return opened && m && length==kManifestSize && !memcmp(m,accepted,length);
}
esp_err_t begin(const uint8_t* m,size_t length) {
    if (opened) return ESP_ERR_INVALID_STATE;
    esp_err_t verified=validateManifest(m,length);
    if (verified!=ESP_OK) return verified;
    const size_t imageSize=u32(m);
    const esp_partition_t* p = esp_ota_get_next_update_partition(nullptr);
    if (!p) return ESP_ERR_NOT_FOUND;
    if (!imageSize || imageSize > p->size) return ESP_ERR_INVALID_SIZE;
    esp_ota_handle_t h = 0;
    esp_err_t err = esp_ota_begin(p, imageSize, &h);
    if (err != ESP_OK) return err;
    target = p;
    handle = h;
    expected = imageSize;
    written = 0;
    memcpy(accepted,m,kManifestSize);
    opened = true;
    return ESP_OK;
}

void abort() {
    if (opened) esp_ota_abort(handle);
    clear();
}

esp_err_t write(size_t offset, const uint8_t* data, size_t length) {
    if (!opened) return ESP_ERR_INVALID_STATE;
    if (!data || !length || offset != written || length > expected - written)
        return ESP_ERR_INVALID_ARG;
    esp_err_t err = esp_ota_write(handle, data, length);
    if (err != ESP_OK) { abort(); return err; }
    written += length;
    return ESP_OK;
}

esp_err_t finish() {
    if (!opened) return ESP_ERR_INVALID_STATE;
    if (written != expected) return ESP_ERR_INVALID_SIZE;
    const esp_partition_t* p = target;
    esp_err_t err = esp_ota_end(handle);
    opened=false; // esp_ota_end consumes the handle even on failure.
    if (err != ESP_OK) { clear(); return err; }
    // Read actual partition bytes, not just incoming BLE bytes.
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    int rc=mbedtls_sha256_starts_ret(&ctx,0);
    uint8_t buffer[1024], digest[32];
    for (size_t offset=0; !rc && offset<expected;) {
        size_t count=expected-offset;
        if (count>sizeof(buffer)) count=sizeof(buffer);
        err=esp_partition_read(p,offset,buffer,count);
        if (err!=ESP_OK) break;
        rc=mbedtls_sha256_update_ret(&ctx,buffer,count);
        offset+=count;
    }
    if (!rc && err==ESP_OK) rc=mbedtls_sha256_finish_ret(&ctx,digest);
    mbedtls_sha256_free(&ctx);
    if (err==ESP_OK && (rc || memcmp(digest,accepted+kHashOffset,32))) err=ESP_ERR_INVALID_CRC;
    clear();
    if (err!=ESP_OK) return err;
    return esp_ota_set_boot_partition(p);
}
}
