#include "device_identity.h"
#include "production_public_key.h"
#include <Preferences.h>
#include <esp_mac.h>
#include <mbedtls/ecdsa.h>
#include <mbedtls/sha256.h>
#include <mbedtls/md.h>
#include <mbedtls/platform_util.h>
#include <cstring>

namespace {
constexpr size_t RecordSize = 80;
constexpr char RecordKey[] = "prodV1";
String pairingCode;

bool deviceId(char (&id)[13]) {
    uint8_t mac[6];
    if (esp_efuse_mac_get_default(mac) != ESP_OK) return false;
    snprintf(id, sizeof(id), "%02X%02X%02X%02X%02X%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return true;
}

bool verifyRecord(const uint8_t* record) {
    char id[13];
    if (!deviceId(id)) return false;
    char hex[33];
    for (size_t i = 0; i < 16; ++i)
        snprintf(hex + 2*i, 3, "%02X", record[i]);
    char message[96];
    snprintf(message, sizeof(message), "LYNRACONTROL|V1|%s|PRODUCTION|%s", id, hex);
    uint8_t hash[32];
    int rc = mbedtls_sha256_ret(reinterpret_cast<const uint8_t*>(message), strlen(message), hash, 0);
    mbedtls_platform_zeroize(hex, sizeof(hex));
    mbedtls_platform_zeroize(message, sizeof(message));
    if (rc != 0) return false;
    mbedtls_ecp_group group;
    mbedtls_ecp_point key;
    mbedtls_mpi r, s;
    mbedtls_ecp_group_init(&group);
    mbedtls_ecp_point_init(&key);
    mbedtls_mpi_init(&r);
    mbedtls_mpi_init(&s);
    const bool ok = mbedtls_ecp_group_load(&group, MBEDTLS_ECP_DP_SECP256R1) == 0 &&
        mbedtls_ecp_point_read_string(&key, 16, ProductionPublicKey::X, ProductionPublicKey::Y) == 0 &&
        mbedtls_ecp_check_pubkey(&group, &key) == 0 &&
        mbedtls_mpi_read_binary(&r, record + 16, 32) == 0 &&
        mbedtls_mpi_read_binary(&s, record + 48, 32) == 0 &&
        mbedtls_ecdsa_verify(&group, hash, sizeof(hash), &key, &r, &s) == 0;
    mbedtls_mpi_free(&s);
    mbedtls_mpi_free(&r);
    mbedtls_ecp_point_free(&key);
    mbedtls_ecp_group_free(&group);
    return ok;
}

bool derivePairing(const uint8_t* record, String& result) {
    char id[13];
    if (!deviceId(id)) return false;
    char message[64];
    snprintf(message, sizeof(message), "LYNRACONTROL|V1|%s|PAIRING", id);
    uint8_t hash[32];
    const auto* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!md || mbedtls_md_hmac(md, record, 16,
        reinterpret_cast<const uint8_t*>(message), strlen(message), hash) != 0) return false;
    constexpr char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    char code[20];
    size_t pos = 0;
    for (unsigned i = 0; i < 16; ++i) {
        if (i && i % 4 == 0) code[pos++] = '-';
        unsigned bit = i * 5;
        unsigned value = 0;
        for (unsigned j = 0; j < 5; ++j) {
            unsigned b = bit + j;
            value = (value << 1) | ((hash[b/8] >> (7-b%8)) & 1);
        }
        code[pos++] = alphabet[value];
    }
    code[pos] = '\0';
    result = code;
    mbedtls_platform_zeroize(hash, sizeof(hash));
    mbedtls_platform_zeroize(code, sizeof(code));
    return result.length() == 19;
}
}

bool DeviceIdentity_Init() {
    pairingCode = "";
    Preferences prefs;
    if (!prefs.begin("identity", false)) return false;
    if (!prefs.isKey(RecordKey)) {
        prefs.end();
        Serial.println("IDENTITY: PRODUCTION NOT ACTIVATED");
        return true;
    }
    uint8_t record[RecordSize] = {};
    bool read = prefs.getBytesLength(RecordKey) == sizeof(record) &&
        prefs.getBytes(RecordKey, record, sizeof(record)) == sizeof(record);
    prefs.end();
    bool ok = read && verifyRecord(record) && derivePairing(record, pairingCode);
    mbedtls_platform_zeroize(record, sizeof(record));
    if (!ok) pairingCode = "";
    Serial.println(ok ? "IDENTITY: PRODUCTION ACTIVE" : "IDENTITY: INVALID PRODUCTION RECORD");
    return ok;
}

const String& DeviceIdentity_PairingCode() { return pairingCode; }
bool DeviceIdentity_IsActivated() { return pairingCode.length() == 19; }

bool DeviceIdentity_Activate(const uint8_t* record, size_t length) {
    if (!record || length != RecordSize || !verifyRecord(record)) return false;
    Preferences prefs;
    if (!prefs.begin("identity", false)) return false;
    uint8_t stored[RecordSize] = {};
    bool ok;
    if (prefs.isKey(RecordKey)) {
        // Retry with identical unique code is allowed; replacement is not.
        ok = prefs.getBytesLength(RecordKey) == sizeof(stored) &&
            prefs.getBytes(RecordKey, stored, sizeof(stored)) == sizeof(stored) &&
            verifyRecord(stored) && memcmp(stored, record, 16) == 0;
    } else {
        ok = prefs.putBytes(RecordKey, record, RecordSize) == RecordSize &&
            prefs.getBytes(RecordKey, stored, sizeof(stored)) == sizeof(stored) &&
            memcmp(stored, record, RecordSize) == 0;
    }
    prefs.end();
    mbedtls_platform_zeroize(stored, sizeof(stored));
    if (ok) Serial.println("IDENTITY: PRODUCTION SAVED - REBOOT REQUIRED");
    return ok;
}
