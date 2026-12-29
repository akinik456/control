#include "device_identity.h"
#include "production_public_key.h"
#include "hardware_profile.h"
#include "plc_program_store.h"
#include <Preferences.h>
#include <esp_mac.h>
#include <mbedtls/ecdsa.h>
#include <mbedtls/sha256.h>
#include <mbedtls/md.h>
#include <mbedtls/platform_util.h>
#include <cstring>

namespace {
constexpr size_t SignatureSize = 64;
constexpr size_t HeaderSize = 18; // version LE16 + unique code[16]
constexpr char RecordKey[] = "production";
ProductionIdentity identity{};

uint16_t le16(const uint8_t* p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
uint32_t le32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
           (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
bool copyField(char* dst, size_t capacity, const uint8_t* p, size_t n) {
    if (!n || n >= capacity) return false;
    for (size_t i=0; i<n; ++i) {
        const uint8_t c=p[i];
        if (!((c>='A' && c<='Z') || (c>='a' && c<='z') ||
              (c>='0' && c<='9') || c=='-' || c=='_' || c=='.')) return false;
    }
    memcpy(dst,p,n); dst[n]=0; return true;
}
bool parseRecord(const uint8_t* record, size_t length, ProductionIdentity& out) {
    if (!record || length < HeaderSize + SignatureSize ||
        length > kProductionRecordMax || le16(record)!=1) return false;
    out = ProductionIdentity{};
    const size_t end=length-SignatureSize;
    uint16_t previous=0;
    uint16_t required=0;
    for (size_t pos=HeaderSize; pos<end;) {
        if (end-pos<4) return false;
        const uint16_t type=le16(record+pos), n=le16(record+pos+2);
        pos+=4;
        if (type<=previous || !n || n>end-pos) return false;
        previous=type;
        const uint8_t* v=record+pos;
        switch(type) {
        case 1: if(n!=1 || v[0]>32) return false; out.di=v[0]; break;
        case 2: if(n!=1 || v[0]>32) return false; out.dout=v[0]; break;
        case 3: if(n!=1) return false; out.ai=v[0]; break;
        case 4: if(n!=1) return false; out.ao=v[0]; break;
        case 5: if(n!=1) return false; out.rs232=v[0]; break;
        case 6: if(n!=1) return false; out.rs485=v[0]; break;
        case 7: if(n!=1 || v[0]>1) return false; out.ble=v[0]; break;
        case 8: if(n!=1 || v[0]>1) return false; out.wifi=v[0]; break;
        case 9: if(n!=1 || v[0]>1) return false; out.rtc=v[0]; break;
        case 0x100: if(!copyField(out.model,sizeof(out.model),v,n)) return false; break;
        case 0x101: if(!copyField(out.pcbId,sizeof(out.pcbId),v,n)) return false; break;
        case 0x102: if(!copyField(out.pcbRevision,sizeof(out.pcbRevision),v,n)) return false; break;
        case 0x103: if(n!=4 || !(out.hardwareProfile=le32(v))) return false; break;
        case 0x104: if(n!=4 || !(out.productionTime=le32(v))) return false; break;
        default: break; // signed extension, not interpreted by this firmware
        }
        if(type>=1 && type<=9) required |= uint16_t(1u<<(type-1));
        if(type>=0x100 && type<=0x104) required |= uint16_t(1u<<(9+type-0x100));
        pos+=n;
    }
    return required==0x3FFF;
}
String pairingCode;

bool deviceId(char (&id)[13]) {
    uint8_t mac[6];
    if (esp_efuse_mac_get_default(mac) != ESP_OK) return false;
    snprintf(id, sizeof(id), "%02X%02X%02X%02X%02X%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return true;
}

bool verifyRecord(const uint8_t* record, size_t length) {
    ProductionIdentity parsed{};
    if (!parseRecord(record,length,parsed)) return false;
    char id[13];
    if (!deviceId(id)) return false;
    // Domain separator + uppercase MAC ASCII + complete unsigned binary record.
    char prefix[64];
    const int prefixLen=snprintf(prefix,sizeof(prefix),"LYNRACONTROL|PRODUCTION|%s|",id);
    if(prefixLen<0 || size_t(prefixLen)>=sizeof(prefix)) return false;
    uint8_t message[64+kProductionRecordMax] = {};
    const size_t body=length-SignatureSize;
    memcpy(message,prefix,prefixLen);
    memcpy(message+prefixLen,record,body);
    uint8_t hash[32];
    int rc=mbedtls_sha256_ret(message,size_t(prefixLen)+body,hash,0);
    mbedtls_platform_zeroize(message,sizeof(message));
    if(rc!=0) return false;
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
        mbedtls_mpi_read_binary(&r, record + length - 64, 32) == 0 &&
        mbedtls_mpi_read_binary(&s, record + length - 32, 32) == 0 &&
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
    identity = ProductionIdentity{};
    Preferences prefs;
    if (!prefs.begin("identity", false)) return false;
    if (!prefs.isKey(RecordKey)) {
        prefs.end();
        Serial.println("IDENTITY: PRODUCTION NOT ACTIVATED");
        return true;
    }
    uint8_t record[kProductionRecordMax] = {};
    const size_t length=prefs.getBytesLength(RecordKey);
    const bool read=length>0 && length<=sizeof(record) &&
        prefs.getBytes(RecordKey,record,length)==length;
    prefs.end();
    ProductionIdentity parsed{};
    const bool ok=read && verifyRecord(record,length) &&
        parseRecord(record,length,parsed) && derivePairing(record+2,pairingCode);
    mbedtls_platform_zeroize(record,sizeof(record));
    if(ok) identity=parsed;
    else pairingCode="";
    Serial.println(ok ? "IDENTITY: PRODUCTION ACTIVE" : "IDENTITY: INVALID PRODUCTION RECORD");
    return ok;
}

const String& DeviceIdentity_PairingCode() { return pairingCode; }
bool DeviceIdentity_IsActivated() { return pairingCode.length()==19; }
const ProductionIdentity& DeviceIdentity_Get() { return identity; }

bool DeviceIdentity_Activate(const uint8_t* record, size_t length) {
    ProductionIdentity parsed{};
    if(!verifyRecord(record,length) || !parseRecord(record,length,parsed)) return false;
    const auto* profile = HardwareProfile::find(parsed.hardwareProfile);
    if (!profile || profile->di != parsed.di || profile->dout != parsed.dout ||
        profile->ai != parsed.ai || profile->ao != parsed.ao ||
        parsed.rs232 != 1 || parsed.rs485 != 1 || parsed.ble != 1 ||
        parsed.wifi != 1 || parsed.rtc != 0) return false;
    Preferences prefs;
    if(!prefs.begin("identity",false)) return false;
    uint8_t stored[kProductionRecordMax]={};
    bool ok=false;
    if(prefs.isKey(RecordKey)) {
        // Allow retry of identical signed content, not replacement.
        ok=prefs.getBytesLength(RecordKey)==length &&
            prefs.getBytes(RecordKey,stored,length)==length &&
            verifyRecord(stored,length) &&
            memcmp(stored,record,length-SignatureSize)==0;
    } else if (PlcProgramStore::initializeForProduction()) {
        // Only commit identity after storage is ready.
        ok=prefs.putBytes(RecordKey,record,length)==length &&
            prefs.getBytes(RecordKey,stored,length)==length &&
            memcmp(stored,record,length)==0;
    }
    prefs.end();
    mbedtls_platform_zeroize(stored,sizeof(stored));
    if(ok) Serial.println("IDENTITY: PRODUCTION SAVED - REBOOT REQUIRED");
    return ok;
}

// Prove possession of the factory-generated device secret without exposing it.
// The proof is scoped to this device and its authenticated Firebase UID.
bool DeviceIdentity_CreateRegistrationProof(const char* authUid, char* dest, size_t capacity) {
    if (!dest || capacity < 65) return false;
    dest[0] = 0;
    if (!authUid || !DeviceIdentity_IsActivated()) return false;
    const size_t uidLength = strlen(authUid);
    if (!uidLength || uidLength > 128) return false;
    char id[13];
    if (!deviceId(id)) return false;
    char message[192];
    const int n = snprintf(message, sizeof(message),
        "LYNRACONTROL|V1|%s|REGISTER|%s", id, authUid);
    if (n < 0 || size_t(n) >= sizeof(message)) return false;

    Preferences prefs;
    if (!prefs.begin("identity", true)) return false;
    uint8_t record[kProductionRecordMax] = {};
    const size_t length = prefs.getBytesLength(RecordKey);
    const bool read = length >= HeaderSize + SignatureSize &&
        length <= sizeof(record) && prefs.getBytes(RecordKey, record, length) == length;
    prefs.end();
    uint8_t digest[32] = {};
    const auto* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    const bool ok = read && verifyRecord(record, length) && md &&
        mbedtls_md_hmac(md, record + 2, 16,
            reinterpret_cast<const uint8_t*>(message), size_t(n), digest) == 0;
    mbedtls_platform_zeroize(record, sizeof(record));
    if (ok) {
        constexpr char hex[] = "0123456789abcdef";
        for (size_t i = 0; i < sizeof(digest); ++i) {
            dest[i*2] = hex[digest[i] >> 4];
            dest[i*2+1] = hex[digest[i] & 15];
        }
        dest[64] = 0;
    }
    mbedtls_platform_zeroize(digest, sizeof(digest));
    return ok;
}
