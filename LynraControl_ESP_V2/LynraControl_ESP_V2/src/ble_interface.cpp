#include <Arduino.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <atomic>
#include <mbedtls/platform_util.h>
#include "device_api.h"
#include "plc_manager.h"
#include "device_identity.h"
#include "device_config.h"
#include "modbus_slave.h"
#include "ble_interface.h"
#include "wifi_interface.h"
#include "rtc_ble.h"


#include "sdkconfig.h"
#if defined(CONFIG_IDF_TARGET_ESP32)
#include "display_ble.h"
#endif
#if defined(CONFIG_BT_NIMBLE_ENABLED)
#include "esp_nimble_hci.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "os/os_mbuf.h"
#else
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#endif
#include "firmware_update.h"
#include <esp_ota_ops.h>

#define SERVICE_UUID "8d21a100-64c2-4c3a-9d1e-123456789abc"
#define WRITE_UUID "8d21a101-64c2-4c3a-9d1e-123456789abc"
#define NOTIFY_UUID "8d21a102-64c2-4c3a-9d1e-123456789abc"

#if defined(CONFIG_BT_NIMBLE_ENABLED)
static uint16_t notifyHandle = 0;
static std::atomic<uint16_t> connHandle{BLE_HS_CONN_HANDLE_NONE};
// Adapter preserves the existing protocol's setValue/notify interface.
class NativeNotify {
    uint8_t buffer[244];
    size_t length = 0;
public:
    void setValue(const uint8_t* data, size_t n) {
        length = n <= sizeof(buffer) ? n : 0;
        if (length) memcpy(buffer, data, length);
    }
    void setValue(const char* data) { setValue(reinterpret_cast<const uint8_t*>(data), strlen(data)); }
    void notify() {
        const uint16_t handle = connHandle.load();
        if (!length || handle == BLE_HS_CONN_HANDLE_NONE) return;
        auto* om = ble_hs_mbuf_from_flat(buffer, length);
        if (!om) return;
        int rc = ble_gattc_notify_custom(handle, notifyHandle, om);
        if (rc) Serial.printf("NimBLE notify rc=%d\n", rc);
    }
};
static NativeNotify nativeTx;
static NativeNotify* tx = nullptr;
#else
static BLECharacteristic *tx = nullptr;
#endif
static bool accessReady = false;
static uint8_t lastReportedPlcState = 0xFF;
using DeviceAccess::Channel;
using DeviceAccess::Lock;
static constexpr Channel BLE_CHANNEL = Channel::Ble;
static bool restartPending = false;
static uint32_t restartRequestedMs = 0;

static bool fwReady = false;
static uint32_t fwSize = 0, fwLastMs = 0;
static constexpr uint32_t FW_TIMEOUT_MS = 30000;
static uint32_t fwLastOffset = 0;
static uint16_t fwLastLength = 0;
static uint8_t fwLastData[200];
// Publish transaction state before releasing the shared mutex.
static void unlockAccess() {
    if (restartPending) DeviceAccess::setLock(Lock::Restart, BLE_CHANNEL);
    else if (FirmwareUpdate::active() || fwReady) DeviceAccess::setLock(Lock::Firmware, BLE_CHANNEL);
    else if (DeviceAccess::currentLock()==Lock::Firmware && DeviceAccess::lockOwner()==BLE_CHANNEL)
        DeviceAccess::setLock(Lock::None, Channel::None);
    DeviceAccess::give();
}
static void fwAbort() {
    FirmwareUpdate::abort();
    fwSize = 0; fwLastLength = 0;
    Serial.println("FW ABORT: STOP");
}





// One client at a time. Advertising resumes only after worker cleanup.
struct BleRxPacket {
    uint16_t length;
    uint8_t data[512];
};
static QueueHandle_t rxQueue = nullptr;
static TaskHandle_t bleWorker = nullptr;
static std::atomic<bool> connected{false};
static std::atomic<bool> disconnectPending{false};

bool bleIsConnected() { return connected.load(); }

#if !defined(CONFIG_BT_NIMBLE_ENABLED)
class ServerCallbacks : public BLEServerCallbacks
{
    void onConnect(BLEServer *server, esp_ble_gatts_cb_param_t *param) override
    {
        connected.store(true);
        Serial.println("BLE CLIENT CONNECTED");
        server->updateConnParams(param->connect.remote_bda, 6, 12, 0, 400);
        Serial.println("BLE FAST INTERVAL REQUESTED");
    }
    void onDisconnect(BLEServer *server) override
		{
				Serial.println("BLE DISCONNECT CALLBACK");

				connected.store(false);
				disconnectPending.store(true);
				xTaskNotifyGive(bleWorker);
		}
};
#endif
#include "lynra_protocol.h"

static void sendAck(uint32_t seq)
{
    if (tx == nullptr)
        return;

    uint8_t ack[27] = {};

    ack[0] = 0x4C;
    ack[1] = 0x43;
    ack[2] = 1;
    ack[3] = 23;
    ack[16] = 0x02;

    for (int i = 0; i < 4; ++i)
        ack[17 + i] = (seq >> (8 * i)) & 0xFF;

    const uint32_t crc =
        LynraProtocol::calculateCRC32(ack + 2, 21);

    for (int i = 0; i < 4; ++i)
        ack[23 + i] = (crc >> (8 * i)) & 0xFF;

    tx->setValue(ack, sizeof(ack));
    tx->notify();

    Serial.printf("BLE TX: ACK SEQ=%lu\n",
                  (unsigned long)seq);
}
static void sendPlcStatus(uint32_t seq)
{
    if (tx == nullptr)
        return;

    uint8_t frame[28] = {};

    frame[0] = 0x4C;
    frame[1] = 0x43;
    frame[2] = 1;
    frame[3] = 23;
    frame[16] = 0x30;

    for (int i = 0; i < 4; ++i)
        frame[17 + i] = (seq >> (8 * i)) & 0xFF;

    frame[21] = 1; // Payload uzunluğu
    frame[23] = DeviceApi::getState();
    lastReportedPlcState = frame[23];

    const uint32_t crc =
        LynraProtocol::calculateCRC32(frame + 2, 22);

    for (int i = 0; i < 4; ++i)
        frame[24 + i] = (crc >> (8 * i)) & 0xFF;

    tx->setValue(frame, sizeof(frame));
    tx->notify();

    Serial.printf("BLE TX: STATUS=%u SEQ=%lu\n",
                  frame[23], (unsigned long)seq);
}

static void sendIoResponse(uint32_t seq)
{
    DeviceApi::IoSnapshot io{};
    if (!tx || !DeviceApi::readIo(io)) return;
    uint8_t frame[44] = {};
    frame[0] = 0x4C;
    frame[1] = 0x43;
    frame[2] = 1;
    frame[3] = 23;
    frame[16] = 0x33;
    frame[21] = 17;
    for (int i = 0; i < 4; ++i)
    {
        frame[17+i] = (seq >> (8*i)) & 0xFF;
        frame[23+i] = (io.inputs >> (8*i)) & 0xFF;
        frame[27+i] = (io.outputs >> (8*i)) & 0xFF;
    }
    for (int i = 0; i < 8; ++i)
        frame[31+i] = (io.timeMs >> (8*i)) & 0xFF;
    frame[39] = io.manual ? 1 : 0;
    const uint32_t crc = LynraProtocol::calculateCRC32(frame + 2, 38);
    for (int i = 0; i < 4; ++i)
        frame[40+i] = (crc >> (8*i)) & 0xFF;
    tx->setValue(frame, sizeof(frame));
    tx->notify();
}
static void sendEvents(uint32_t seq, uint32_t cursor)
{
    uint8_t frame[27 + 6 + 160] = {};
    DeviceApi::IoEventBatch batch{};
    if (!tx || !DeviceApi::readEvents(cursor, batch)) return;
    const uint16_t len = 6 + 16 * batch.count;
    frame[0]=0x4C; frame[1]=0x43; frame[2]=1; frame[3]=23; frame[16]=0x35;
    frame[21]=len & 255; frame[22]=len >> 8;
    for (int i=0;i<4;++i) { frame[17+i]=seq>>(8*i); frame[23+i]=batch.first>>(8*i); }
    frame[27]=batch.lost ? 1 : 0; frame[28]=batch.count;
    for (uint8_t j=0;j<batch.count;++j) {
        const auto &e=batch.records[j];
        uint8_t *p=frame+29+16*j;
        for (int i=0;i<8;++i) p[i]=e.ms>>(8*i);
        for (int i=0;i<4;++i) { p[8+i]=e.inputs>>(8*i); p[12+i]=e.outputs>>(8*i); }
    }
    const uint32_t crc = LynraProtocol::calculateCRC32(frame+2,21+len);
    for (int i=0;i<4;++i) frame[23+len+i]=crc>>(8*i);
    tx->setValue(frame,27+len); tx->notify();
}
// Program readback: request/response, one chunk per request.
// The existing upload buffer is reused only outside programming sessions.
static void sendReadFrame(uint8_t type, uint32_t seq,
                          const uint8_t *payload, uint16_t len)
{
    if (!tx || len > 204) return;
    uint8_t frame[27 + 204] = {};
    frame[0]=0x4C; frame[1]=0x43; frame[2]=1; frame[3]=23;
    frame[16]=type; frame[21]=len & 255; frame[22]=len >> 8;
    for (int i=0;i<4;++i) frame[17+i]=seq>>(8*i);
    memcpy(frame+23,payload,len);
    const uint32_t crc=LynraProtocol::calculateCRC32(frame+2,21+len);
    for (int i=0;i<4;++i) frame[23+len+i]=crc>>(8*i);
    tx->setValue(frame,27+len); tx->notify();
}

static void sendActionValues(uint32_t seq, uint8_t rule, uint8_t action)
{
    DeviceApi::ActionValues result{};
    DeviceApi::readActionValues(rule, action, result);
    uint8_t payload[204] = {rule, action, result.status, result.type, result.count};
    uint16_t length=5;
    for (uint8_t i=0;i<result.count;++i) {
        payload[length++]=result.items[i].id;
        const uint64_t bits=static_cast<uint64_t>(result.items[i].value);
        for (int j=0;j<8;++j) payload[length++]=bits>>(8*j);
    }
    sendReadFrame(0x45, seq, payload, length);
}

static void sendProgramInfo(uint32_t seq)
{
    uint32_t readProgramSize=0, readProgramCRC=0;
    if (!DeviceApi::programInfo(BLE_CHANNEL,readProgramSize,readProgramCRC)) return;
    uint8_t payload[8]={};
    for (int i=0;i<4;++i) {
        payload[i]=uint32_t(readProgramSize)>>(8*i);
        payload[4+i]=readProgramCRC>>(8*i);
    }
    sendReadFrame(0x41,seq,payload,sizeof(payload));
    Serial.printf("PROGRAM READ: SIZE=%lu CRC=%08lX\n",
                  (unsigned long)readProgramSize,(unsigned long)readProgramCRC);
}

static void sendProgramChunk(uint32_t seq,uint32_t offset)
{
    uint8_t payload[204]={};
    for (int i=0;i<4;++i) payload[i]=offset>>(8*i);
    size_t count=DeviceApi::programChunk(BLE_CHANNEL,offset,payload+4,200);
    sendReadFrame(0x43,seq,payload,4+count);
}

// OTA responses: 0x56, payload [command, esp_err_t LE32, value LE32].
// FW_INFO value is target capacity; other values are received bytes.
static uint32_t fwU32(const uint8_t* p) {
    uint32_t v=0; for (int i=0;i<4;++i) v |= uint32_t(p[i]) << (8*i); return v;
}
static void fwReply(uint8_t cmd, uint32_t seq, esp_err_t err, uint32_t value) {
    uint8_t p[9]={cmd};
    for (int i=0;i<4;++i) { p[1+i]=uint32_t(err)>>(8*i); p[5+i]=value>>(8*i); }
    sendReadFrame(0x56,seq,p,sizeof(p));
}
static void handleFirmware(uint8_t type, uint32_t seq, const uint8_t* p, uint16_t n) {
    esp_err_t err=ESP_ERR_INVALID_ARG;
    uint32_t value=FirmwareUpdate::received();
    if (type==0x50 && n==0) {
        const auto* target=esp_ota_get_next_update_partition(nullptr);
        err=target ? ESP_OK : ESP_ERR_NOT_FOUND;
        value=target ? target->size : 0;
    } else if (type==0x51 && n==FirmwareUpdate::kManifestSize) {
        uint32_t size=fwU32(p);
        const auto* target=esp_ota_get_next_update_partition(nullptr);
        if (DeviceApi::programActive() || fwReady) err=ESP_ERR_INVALID_STATE;
        else if (FirmwareUpdate::active()) {
            err=(FirmwareUpdate::matchesManifest(p,n) && FirmwareUpdate::received()==0) ? ESP_OK : ESP_ERR_INVALID_STATE;
        } else if (!target || !size || size>target->size) err=ESP_ERR_INVALID_SIZE;
        else {
            err=FirmwareUpdate::begin(p,n);
            if (err==ESP_OK) {
                DeviceApi::stop(BLE_CHANNEL);
                DeviceApi::setManualMode(BLE_CHANNEL, false);
            }
            if (err==ESP_OK) { fwSize=size; fwLastLength=0; DeviceApi::clearProgramRead(BLE_CHANNEL); }
        }
        value=FirmwareUpdate::received();
    } else if (type==0x52 && n>4 && n<=204 && FirmwareUpdate::active()) {
        uint32_t offset=fwU32(p); uint16_t count=n-4;
        if (fwLastLength==count && offset==fwLastOffset &&
            offset+count==FirmwareUpdate::received() && !memcmp(fwLastData,p+4,count)) err=ESP_OK;
        else {
            err=FirmwareUpdate::write(offset,p+4,count);
            if (err==ESP_OK) { fwLastOffset=offset; fwLastLength=count; memcpy(fwLastData,p+4,count); }
        }
        value=FirmwareUpdate::received();
    } else if (type==0x53 && n==0) {
        if (fwReady) err=ESP_OK;
        else if (FirmwareUpdate::active()) {
            err=FirmwareUpdate::finish();
            if (err==ESP_OK) fwReady=true;
        } else err=ESP_ERR_INVALID_STATE;
        value=fwReady ? fwSize : FirmwareUpdate::received();
    } else if (type==0x54 && n==0) {
        if (fwReady) err=ESP_ERR_INVALID_STATE;
        else { fwAbort(); err=ESP_OK; value=0; }
    } else if (type==0x55 && n==0 && fwReady) {
        err=ESP_OK; value=fwSize;
        restartPending=true; restartRequestedMs=millis();
    }
    if (err==ESP_OK && FirmwareUpdate::active()) fwLastMs=millis();
    if (type!=0x52 || err!=ESP_OK) Serial.printf("FW CMD=%02X ERR=%s VALUE=%lu\n",type,esp_err_to_name(err),(unsigned long)value);
    fwReply(type,seq,err,value);
}

static bool transferPause = false; // BLE worker only
static void releaseIdlePause() {
    if (transferPause && !DeviceApi::programTransferOwned(BLE_CHANNEL)) {
        wifiInterfaceResume();
        transferPause = false;
    }
}
// Production transfer is serialized by DeviceAccess, with a bounded RAM buffer.
static uint8_t productionBuffer[kProductionRecordMax] = {};
static uint16_t productionSize = 0, productionReceived = 0;
static uint32_t productionLastMs = 0;
static void clearProductionTransfer() {
    mbedtls_platform_zeroize(productionBuffer, sizeof(productionBuffer));
    productionSize = productionReceived = 0;
}
static void expireProductionTransfer() {
    if (productionSize && uint32_t(millis()-productionLastMs) >= 30000)
        clearProductionTransfer();
}
// 74 begin (length LE16), 80 data (offset LE16 + bytes), 82 finish, 84 abort.
// Responses: success byte + next offset LE16.
static void handleProduction(uint8_t type, uint32_t seq, const uint8_t* p, size_t n) {
    expireProductionTransfer();
    bool ok = false;
    uint16_t next = productionReceived;
    if (!DeviceApi::programActive() && !DeviceConfig::hardwareReady()) {
        if (type == 0x74 && n == 2) {
            const uint16_t size = uint16_t(p[0]) | (uint16_t(p[1]) << 8);
            if (size >= 82 && size <= sizeof(productionBuffer)) {
                clearProductionTransfer(); productionSize = size; next = 0; ok = true;
            }
        } else if (type == 0x80 && productionSize && n > 2 && n <= 202) {
            const uint16_t offset = uint16_t(p[0]) | (uint16_t(p[1]) << 8);
            const size_t count = n-2;
            if (size_t(offset)+count <= productionSize) {
                if (offset == productionReceived) {
                    memcpy(productionBuffer+offset,p+2,count);
                    productionReceived += count; ok = true;
                } else if (size_t(offset)+count <= productionReceived &&
                           !memcmp(productionBuffer+offset,p+2,count)) ok = true;
            }
            next = productionReceived;
        } else if (type == 0x82 && n == 0 && productionSize && productionReceived == productionSize) {
            ok = DeviceIdentity_Activate(productionBuffer,productionSize);
            // Retain complete data until timeout/disconnect so a lost reply can be retried.
        } else if (type == 0x84 && n == 0) {
            clearProductionTransfer(); next = 0; ok = true;
        }
    }
    if (ok) productionLastMs = millis();
    const uint8_t reply[3] = {uint8_t(ok), uint8_t(next), uint8_t(next >> 8)};
    sendReadFrame(type+1,seq,reply,sizeof(reply));
}

static void processPacket(const std::string& value)
{
    if (!accessReady)
        return;

    const auto* raw = reinterpret_cast<const uint8_t*>(value.data());
    if (LynraProtocol::verifyFrame(raw, value.size()) &&
        (((raw[16] == 0x10 || raw[16] == 0xBA) && value.size() == 35) ||
         (raw[16] == 0x40 && value.size() == 27))) {
        wifiInterfaceRequestPause();
        transferPause = true;
        const uint32_t started = millis();
        while (!wifiInterfacePauseReady() && connected.load() &&
               uint32_t(millis()-started) < 20000) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        if (!connected.load() || !wifiInterfacePauseReady()) {
            Serial.println("[WIFI] TRANSFER PAUSE FAILED");
            return; // no ACK; phone can retry
        }
    }
    if (!DeviceAccess::take(pdMS_TO_TICKS(1000)))
    {
        Serial.println("BLE RX: MUTEX TIMEOUT");
        return;
    }
    DeviceApi::serviceProgramTimeout();

    const uint8_t *data =
        reinterpret_cast<const uint8_t *>(value.data());

    if (LynraProtocol::verifyFrame(data, value.size()))
    {
        const uint8_t type = data[16];

        const uint32_t seq =
            (uint32_t)data[17] |
            ((uint32_t)data[18] << 8) |
            ((uint32_t)data[19] << 16) |
            ((uint32_t)data[20] << 24);

        // A1 read-only snapshot: separate from the unchanged 31-byte B1 response.
        if (type == 0xBE) {
            const uint16_t n=uint16_t(data[21]) | (uint16_t(data[22])<<8);
            PlcAnalogSnapshot s{};
            const bool allowed=n==0 && DeviceConfig::hardwareReady() &&
                !restartPending && !fwReady && !FirmwareUpdate::active() && !DeviceApi::programActive() &&
                (DeviceAccess::currentLock()==Lock::None ||
                 (DeviceAccess::currentLock()==Lock::Test && DeviceAccess::lockOwner()==BLE_CHANNEL));
            uint8_t reply[81]={};
            size_t size=1;
            if (allowed && plcReadAnalogSnapshot(s)) {
                reply[0]=1;
                reply[1]=(s.configured?1:0)|(s.used?2:0)|(s.present?4:0)|(s.valid?8:0)|
                    (s.test?16:0)|(s.benchEnabled?32:0)|(s.hardwareReady?64:0);
                reply[2]=s.type; reply[3]=s.decimals;
                const uint32_t raw=static_cast<uint32_t>(s.raw);
                for(unsigned j=0;j<4;++j) reply[4+j]=raw>>(8*j);
                const uint64_t fields[]={static_cast<uint64_t>(s.scaled),
                    static_cast<uint64_t>(s.minimum),static_cast<uint64_t>(s.maximum)};
                for(unsigned i=0;i<3;++i) for(unsigned j=0;j<8;++j) reply[8+i*8+j]=fields[i]>>(8*j);
                reply[32]=strlen(s.unit);
                memcpy(reply+33,s.unit,reply[32]); size=33+reply[32];
            }
            sendReadFrame(0xBF,seq,reply,size);
            unlockAccess();return;
        }
        // Separate commissioning wire protocol. Only the BLE owner can mutate it.
        if (type == 0xB0 || type == 0xB2 || type == 0xB4 || type == 0xB6 || type == 0xB8 || type == 0xBC) {
            const uint16_t n=uint16_t(data[21]) | (uint16_t(data[22])<<8);
            const bool allowed=DeviceConfig::hardwareReady() && !restartPending && !fwReady &&
                !FirmwareUpdate::active() && !DeviceApi::programActive();
            bool ok=false;
            PlcTestSnapshot snapshot{};
            if (allowed) {
                if (type==0xB0 && n==0) ok=true;
                else if (type==0xB2 && n==1 && data[23]>=1 && data[23]<=3)
                    ok=DeviceApi::testBegin(BLE_CHANNEL,static_cast<PlcTestMode>(data[23]));
                else if (type==0xB4 && n==2 && data[24]<=2)
                    ok=DeviceApi::testSetInput(BLE_CHANNEL,data[23],data[24]);
                else if (type==0xB6 && n==2 && data[24]<=1)
                    ok=DeviceApi::testSetOutput(BLE_CHANNEL,data[23],data[24]!=0);
                else if (type==0xB8 && n==0) ok=DeviceApi::testEnd(BLE_CHANNEL);
                else if (type==0xBC && n==5 && data[23]<=1 &&
                         DeviceAccess::currentLock()==Lock::Test &&
                         DeviceAccess::lockOwner()==BLE_CHANNEL) {
                    // DeviceAccess mutex is held by processPacket.
                    const uint32_t bits=uint32_t(data[24]) | (uint32_t(data[25])<<8) |
                        (uint32_t(data[26])<<16) | (uint32_t(data[27])<<24);
                    int32_t raw;
                    memcpy(&raw, &bits, sizeof(raw));
                    ok=plcTestSetAnalogRaw(data[23]!=0,raw);
                }
                // Only successful commands refresh the test lease.
                if (ok) ok=DeviceApi::testRead(BLE_CHANNEL,snapshot);
            }
            uint8_t reply[31]={uint8_t(ok),static_cast<uint8_t>(snapshot.mode),uint8_t(snapshot.hold)};
            const uint32_t fields[]={snapshot.physicalInputs,snapshot.effectiveInputs,snapshot.programOutputs,
                snapshot.physicalOutputs,snapshot.markers,snapshot.forceMask,snapshot.forceValues};
            for (unsigned i=0;i<7;++i) for(unsigned j=0;j<4;++j)reply[3+i*4+j]=fields[i]>>(8*j);
            sendReadFrame(0xB1,seq,reply,sizeof(reply));
            unlockAccess();return;
        }
        if (DeviceAccess::currentLock()==Lock::Test &&
            type!=0x01 && type!=0x31 && type!=0x32 && type!=0x34 && type!=0x44 &&
            type!=0x21 && type!=0x6C) {
            unlockAccess();return;
        }

#if defined(CONFIG_IDF_TARGET_ESP32)
        // Display settings cannot interleave a program, OTA or restart.
        // The existing DeviceAccess mutex serializes worker/timeout/reset.
        if (DisplayBle::isCommand(type)) {
            const bool allowed = DeviceConfig::hardwareReady() && !restartPending &&
                !fwReady && !FirmwareUpdate::active() && !DeviceApi::programActive() &&
                DeviceAccess::currentLock() == Lock::None;
            DisplayBle::handle(type,seq,data+23,uint16_t(data[21]) | (uint16_t(data[22])<<8),
                               millis(),allowed,sendReadFrame);
            unlockAccess(); return;
        }
        if (type == 0x10 || type == 0xBA || type == 0x51 || type == 0x38)
            DisplayBle::reset();
#endif
        if (RtcBle::isCommand(type)) {
            const bool readAllowed = DeviceConfig::hardwareReady() && !restartPending &&
                !fwReady && !FirmwareUpdate::active() && !DeviceApi::programActive() &&
                DeviceAccess::currentLock() == Lock::None;
            const bool writeAllowed = readAllowed && DeviceApi::getState() == 0 &&
                DeviceAccess::manualOwner() == Channel::None;
            RtcBle::handle(type,seq,data+23,uint16_t(data[21]) | (uint16_t(data[22])<<8),
                           readAllowed,writeAllowed,sendReadFrame);
            unlockAccess(); return;
        }
        if (!DeviceConfig::hardwareReady() && type != 0x01 && type != 0x31 && type != 0x38 &&
            type != 0x62 && type != 0x70 && type != 0x72 && type != 0x74 && type != 0x76 &&
            type != 0x80 && type != 0x82 && type != 0x84) {
            unlockAccess(); return;
        }
        if (FirmwareUpdate::active() && (uint32_t)(millis()-fwLastMs)>FW_TIMEOUT_MS) fwAbort();
        if (type>=0x50 && type<=0x55 && !restartPending) {
            handleFirmware(type,seq,data+23,uint16_t(data[21]) | (uint16_t(data[22])<<8));
            unlockAccess(); return;
        }
        if (FirmwareUpdate::active() || fwReady) {
            unlockAccess(); return;
        }
        if (type == 0x38) {
            if (value.size() == 27 && !DeviceApi::programActive()) {
                if (!restartPending) {
                    restartPending = true;
                    restartRequestedMs = millis();
                }
                sendAck(seq);
            }
            unlockAccess();
            return;
        }
        if (restartPending) {
            unlockAccess();
            return;
        }

        if (type == 0x36 || type == 0x37 || type == 0x39) {
            bool ok = false;
            if (!DeviceApi::programActive()) {
                if (type == 0x36 && value.size() == 28 && data[23] <= 1)
                    ok = DeviceApi::setManualMode(BLE_CHANNEL, data[23] != 0);
                if (type == 0x37 && value.size() == 29 && data[23] < DeviceConfig::kInputCount && data[24] <= 1)
                    ok = DeviceApi::setInput(BLE_CHANNEL, data[23], data[24] != 0);
                if (type == 0x39 && value.size() == 29 &&
                    data[23] < DeviceConfig::kOutputCount && data[24] <= 1)
                    ok = DeviceApi::setOutput(BLE_CHANNEL, data[23], data[24] != 0);
            }
            if (ok) sendAck(seq);
            unlockAccess();
            return;
        }
				if (type == 0x60)
				{
						if (value.size() == 27 && !DeviceApi::programActive())
						{
								char code[20] = {};

								if (DeviceApi::readPairingCode(code, sizeof(code)))
								{
										sendReadFrame(
												0x61,
												seq,
												reinterpret_cast<const uint8_t *>(code),
												19
										);
								}
						}

						unlockAccess();
						return;
				}
				// Device ID
if (type == 0x62)
{
    if (value.size() == 27 && !DeviceApi::programActive())
    {
        DeviceApi::DeviceInfo info{};

        if (DeviceApi::readInfo(info))
            sendReadFrame(0x63, seq, info.deviceId, 6);
    }

    unlockAccess();
    return;
}

// WiFi license status
if (type == 0x64)
{
    if (value.size() == 27 && !DeviceApi::programActive())
    {
        uint8_t status =
            DeviceApi::readWifiLicense() ? 1 : 0;

        sendReadFrame(0x65, seq, &status, 1);
    }

    unlockAccess();
    return;
}

// WiFi license activation
if (type == 0x66)
{
    uint8_t result = 0;

    if (value.size() == 113 && !DeviceApi::programActive())
    {
        char code[87] = {};

        memcpy(code, data + 23, 86);

        if (DeviceApi::activateWifiLicense(BLE_CHANNEL, code))
            result = 1;
    }

    Serial.printf(
        "WIFI LICENSE ACTIVATION: %s\n",
        result ? "OK" : "FAILED");

    sendReadFrame(0x67, seq, &result, 1);

    unlockAccess();
    return;
}
// WiFi configuration
if (type == 0x68)
{
    uint8_t result = 0;

    if (value.size() >= 30 &&
        value.size() <= 124 &&
        !DeviceApi::programActive())
    {
        const uint8_t ssidLength = data[23];
        const uint8_t passwordLength = data[24];

        if (ssidLength >= 1 &&
            ssidLength <= 32 &&
            passwordLength <= 63 &&
            value.size() ==
                29 + ssidLength + passwordLength &&
            !memchr(data + 25, 0,
                    ssidLength + passwordLength))
        {
            char ssid[33] = {};
            char password[64] = {};

            memcpy(ssid, data + 25, ssidLength);

            memcpy(password,
                   data + 25 + ssidLength,
                   passwordLength);

            if (DeviceApi::saveWifiConfig(
                    BLE_CHANNEL, ssid, password))
            {
                result = 1;
            }
        }
    }

    Serial.printf(
        "WIFI CONFIG SAVE: %s\n",
        result ? "OK" : "FAILED");

    sendReadFrame(0x69, seq, &result, 1);

    unlockAccess();
    return;
}
// WiFi connection status
if (type == 0x6A)
{
    if (value.size() == 27 && !DeviceApi::programActive())
    {
        const uint8_t status = DeviceApi::readWifiState();

        sendReadFrame(0x6B, seq, &status, 1);
    }

    unlockAccess();
    return;
}

        // Persistent RS232 event streaming configuration.
        if (type == 0x6C) {
            if (value.size() == 27 && !DeviceApi::programActive()) {
                const uint8_t enabled = DeviceApi::readRs232Events() ? 1 : 0;
                sendReadFrame(0x6D, seq, &enabled, 1);
            }
            unlockAccess();
            return;
        }
        if (type == 0x6E) {
            uint8_t result = 0;
            if (value.size() == 28 && data[23] <= 1 && !DeviceApi::programActive()) {
                result = DeviceApi::setRs232Events(BLE_CHANNEL, data[23] != 0) ? 1 : 0;
            }
            sendReadFrame(0x6F, seq, &result, 1);
            unlockAccess();
            return;
        }

        // Read-only firmware version: uint32 little-endian (0x00MMmmpp).
        if (type == 0x70) {
            if (value.size() == 27 && !DeviceApi::programActive()) {
                const uint32_t version = DeviceConfig::kFirmwareVersionCode;
                uint8_t payload[4] = {};
                for (int i = 0; i < 4; ++i)
                    payload[i] = uint8_t(version >> (8 * i));
                sendReadFrame(0x71, seq, payload, sizeof(payload));
                Serial.printf("BLE TX: FW_VERSION=%s SEQ=%lu\n",
                              DeviceConfig::kFirmwareVersion, (unsigned long)seq);
            }
            unlockAccess();
            return;
        }

        // Public identity: target byte, format LE16, sorted TLVs (type/length LE16).
        if (type == 0x76) {
            if (value.size() == 27 && !DeviceApi::programActive()) {
#if defined(CONFIG_IDF_TARGET_ESP32S3)
                constexpr uint8_t targetId = 2;
#else
                constexpr uint8_t targetId = 1;
#endif
                uint8_t payload[204] = {targetId,1,0};
                uint16_t len = 3;
                const auto& id = DeviceIdentity_Get();
                auto append = [&](uint16_t type,const void* v,uint16_t n) {
                    if (len+4+n > sizeof(payload)) return;
                    payload[len++]=uint8_t(type); payload[len++]=uint8_t(type>>8);
                    payload[len++]=uint8_t(n); payload[len++]=uint8_t(n>>8);
                    memcpy(payload+len,v,n); len+=n;
                };
                if (DeviceIdentity_IsActivated()) {
                    const uint8_t caps[]={id.di,id.dout,id.ai,id.ao,id.rs232,id.rs485,id.ble,id.wifi,id.rtc};
                    for (uint16_t i=0;i<9;++i) append(i+1,caps+i,1);
                    append(0x100,id.model,strlen(id.model));
                    append(0x101,id.pcbId,strlen(id.pcbId));
                    append(0x102,id.pcbRevision,strlen(id.pcbRevision));
                    uint8_t v[4];
                    for(int i=0;i<4;++i) v[i]=uint8_t(id.hardwareProfile>>(8*i));
                    append(0x103,v,4);
                    for(int i=0;i<4;++i) v[i]=uint8_t(id.productionTime>>(8*i));
                    append(0x104,v,4);
                }
                const uint8_t ready=DeviceConfig::hardwareReady()?1:0;
                append(0x105,&ready,1);
                sendReadFrame(0x77,seq,payload,len);
            }
            unlockAccess(); return;
        }

        // Persistent IO ownership and cloud write permissions.
        // Four uint32 masks, little-endian, in DeviceConfig::IoSettings order.
        if (type == 0x78) {
            DeviceApi::IoSettings settings{};
            if (value.size() == 27 && !DeviceApi::programActive() &&
                DeviceApi::readIoSettings(settings)) {
                const uint32_t masks[4] = {settings.modbusInputMask,
                    settings.modbusOutputMask, settings.cloudInputMask,
                    settings.cloudOutputMask};
                uint8_t payload[16] = {};
                for (int m = 0; m < 4; ++m)
                    for (int i = 0; i < 4; ++i)
                        payload[4*m+i] = uint8_t(masks[m] >> (8*i));
                sendReadFrame(0x79, seq, payload, sizeof(payload));
            }
            unlockAccess();
            return;
        }
        if (type == 0x7A) {
            uint8_t result = 0;
            if (value.size() == 43 && !DeviceApi::programActive()) {
                const DeviceApi::IoSettings settings = {
                    fwU32(data+23), fwU32(data+27),
                    fwU32(data+31), fwU32(data+35)};
                result = DeviceApi::setIoSettings(BLE_CHANNEL, settings) ? 1 : 0;
            }
            sendReadFrame(0x7B, seq, &result, 1);
            unlockAccess();
            return;
        }

        // Modbus settings: ID, baud uint32 LE, parity (0=N,1=E,2=O), stop bits.
        if (type == 0x7C) {
            ModbusSettings settings{};
            if (value.size()==27 && !DeviceApi::programActive() && modbusReadSettings(settings)) {
                uint8_t payload[7]={settings.slaveId};
                for(int i=0;i<4;++i) payload[1+i]=uint8_t(settings.baud>>(8*i));
                payload[5]=settings.parity;payload[6]=settings.stopBits;
                sendReadFrame(0x7D,seq,payload,sizeof(payload));
            }
            unlockAccess();return;
        }
        if (type == 0x7E) {
            uint8_t result=0;
            if (value.size()==34 && !DeviceApi::programActive() && !restartPending) {
                const ModbusSettings settings{fwU32(data+24),data[23],data[28],data[29]};
                result=modbusSetSettings(settings)?1:0;
            }
            sendReadFrame(0x7F,seq,&result,1);
            unlockAccess();return;
        }

        // Production status: active identity is available after reboot.
        if (type == 0x72) {
            if (value.size() == 27 && !DeviceApi::programActive()) {
                const uint8_t status = DeviceIdentity_IsActivated() ? 1 : 0;
                sendReadFrame(0x73, seq, &status, 1);
            }
            unlockAccess();
            return;
        }

        if (type == 0x74 || type == 0x80 || type == 0x82 || type == 0x84) {
            handleProduction(type,seq,data+23,value.size()-27);
            unlockAccess(); return;
        }

        if (type == 0x44)
        {
            if (!DeviceApi::programActive() && value.size() == 29)
                sendActionValues(seq, data[23], data[24]);
            unlockAccess();
            return;
        }

        if (type == 0x40 || type == 0x42)
        {
            if (!DeviceApi::programActive()) {
                if (type == 0x40 && value.size() == 27)
                    sendProgramInfo(seq);
                else if (type == 0x42 && value.size() == 31) {
                    uint32_t offset=0;
                    for (int i=0;i<4;++i) offset |= uint32_t(data[23+i]) << (8*i);
                    sendProgramChunk(seq,offset);
                }
            }
            unlockAccess();
            return;
        }

        // Read-only query; response itself confirms receipt.
        if (type == 0x34)
        {
            if (value.size() == 31 && !DeviceApi::programActive()) {
                uint32_t cursor = 0;
                for (int i=0;i<4;++i) cursor |= uint32_t(data[23+i]) << (8*i);
                sendEvents(seq,cursor);
            }
            unlockAccess();
            return;
        }
        if (type == 0x32)
        {
            if (value.size() == 27 && !DeviceApi::programActive())
            {
                // Report state changes from any channel before completing the IO poll.
                if (DeviceApi::getState() != lastReportedPlcState)
                    sendPlcStatus(0);
                sendIoResponse(seq);
            }
            unlockAccess();
            return;
        }

        if (type == 0x01 || type == 0x31 ||
            type == 0x20 || type == 0x21 ||
            type == 0x10 || type == 0xBA || type == 0x11 || type == 0x12)
        {
            Serial.printf("BLE RX: TYPE=0x%02X SEQ=%lu\n",
                          type, (unsigned long)seq);
            if (type == 0x01)
                lastReportedPlcState = 0xFF;
            if (type == 0x20) // RUN
            {
                if (!DeviceApi::programActive() && DeviceApi::run(BLE_CHANNEL))
                    Serial.println("PLC STATE: RUN (BLE)");
                else
                    Serial.println("RUN REJECTED (BLE)");
            }
            else if (type == 0x21) // STOP
            {
                DeviceApi::abortProgram(BLE_CHANNEL);
                DeviceApi::stop(BLE_CHANNEL);
                Serial.println("PLC STATE: STOP (BLE)");
            }
            else if (type == 0x10 || type == 0xBA) {
                if (value.size()!=35 || !DeviceApi::beginProgram(BLE_CHANNEL,fwU32(data+23),fwU32(data+27),type==0x10)) {
                    unlockAccess(); return;
                }
            } else if (type == 0x11) {
                DeviceApi::appendProgram(BLE_CHANNEL,seq,data+23,value.size()-27);
            } else if (type == 0x12) {
                if (value.size()==27) DeviceApi::finishProgram(BLE_CHANNEL);
                else DeviceApi::abortProgram(BLE_CHANNEL);
            }

            sendAck(seq);

            if (type == 0x31 || type == 0x12 ||
                type == 0x20 || type == 0x21)
                sendPlcStatus(seq);
        }

        unlockAccess();
        return;
    }

    // A corrupt framed packet during programming invalidates the session.
    // Do not abort on arbitrary noise while not programming.
    DeviceApi::abortProgram(BLE_CHANNEL);

    if (value == "HELLO")
    {
        Serial.println("BLE RX: HELLO");

        if (tx != nullptr)
        {
            tx->setValue("HELLO_ACK");
            tx->notify();
        }
    }
    unlockAccess();
}

#if defined(CONFIG_BT_NIMBLE_ENABLED)
static uint8_t ownAddrType;
static std::atomic<bool> hostSynced{false};
static const ble_uuid128_t serviceUuid = {{BLE_UUID_TYPE_128}, {0xbc,0x9a,0x78,0x56,0x34,0x12,0x1e,0x9d,0x3a,0x4c,0xc2,0x64,0x00,0xa1,0x21,0x8d}};
static const ble_uuid128_t writeUuid = {{BLE_UUID_TYPE_128}, {0xbc,0x9a,0x78,0x56,0x34,0x12,0x1e,0x9d,0x3a,0x4c,0xc2,0x64,0x01,0xa1,0x21,0x8d}};
static const ble_uuid128_t notifyUuid = {{BLE_UUID_TYPE_128}, {0xbc,0x9a,0x78,0x56,0x34,0x12,0x1e,0x9d,0x3a,0x4c,0xc2,0x64,0x02,0xa1,0x21,0x8d}};
static int nativeAccess(uint16_t, uint16_t, struct ble_gatt_access_ctxt* ctxt, void*) {
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_READ_NOT_PERMITTED;
    if (!connected.load() || disconnectPending.load()) return BLE_ATT_ERR_UNLIKELY;
    BleRxPacket packet{};
    const uint16_t n = OS_MBUF_PKTLEN(ctxt->om);
    if (n > sizeof(packet.data)) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if (os_mbuf_copydata(ctxt->om, 0, n, packet.data)) return BLE_ATT_ERR_UNLIKELY;
    packet.length = n;
    if (xQueueSend(rxQueue, &packet, 0) != pdPASS) return BLE_ATT_ERR_INSUFFICIENT_RES;
    xTaskNotifyGive(bleWorker);
    return 0;
}
static ble_gatt_chr_def nativeChars[3] = {};
static ble_gatt_svc_def nativeServices[2] = {};
static void startNativeAdvertising();
static int nativeGap(struct ble_gap_event* event, void*) {
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            connHandle.store(event->connect.conn_handle);
            connected.store(true);
            Serial.println("BLE CLIENT CONNECTED");
            struct ble_gap_upd_params params{};
            params.itvl_min=6; params.itvl_max=12; params.latency=0; params.supervision_timeout=400;
            int rc=ble_gap_update_params(event->connect.conn_handle, &params);
            Serial.printf("BLE FAST INTERVAL REQUEST rc=%d\n",rc);
        } else startNativeAdvertising();
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        connected.store(false);
        connHandle.store(BLE_HS_CONN_HANDLE_NONE);
        disconnectPending.store(true);
        xTaskNotifyGive(bleWorker);
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (!connected.load() && !disconnectPending.load()) startNativeAdvertising();
        break;
    default: break;
    }
    return 0;
}
static void startNativeAdvertising() {
    if (!hostSynced.load() || connected.load() || disconnectPending.load()) return;
    struct ble_hs_adv_fields fields{};
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids128 = &serviceUuid;
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;
    int rc=ble_gap_adv_set_fields(&fields);
    if (rc) { Serial.printf("NimBLE adv fields rc=%d\n",rc); return; }
    struct ble_hs_adv_fields response{};
    const char* name=ble_svc_gap_device_name();
    response.name=reinterpret_cast<const uint8_t*>(name);
    response.name_len=strlen(name);
    response.name_is_complete=1;
    rc=ble_gap_adv_rsp_set_fields(&response);
    if (rc) { Serial.printf("NimBLE scan response rc=%d\n",rc); return; }
    struct ble_gap_adv_params params{};
    params.conn_mode=BLE_GAP_CONN_MODE_UND;
    params.disc_mode=BLE_GAP_DISC_MODE_GEN;
    rc=ble_gap_adv_start(ownAddrType, nullptr, BLE_HS_FOREVER, &params, nativeGap, nullptr);
    Serial.printf("NimBLE advertising rc=%d\n",rc);
}
static void nativeSync() {
    int rc=ble_hs_id_infer_auto(0, &ownAddrType);
    if (rc) { Serial.printf("NimBLE address rc=%d\n",rc); return; }
    hostSynced.store(true);
    startNativeAdvertising();
}
static void nativeReset(int reason) {
    hostSynced.store(false);
    connHandle.store(BLE_HS_CONN_HANDLE_NONE);
    if (connected.exchange(false)) {
        disconnectPending.store(true);
        xTaskNotifyGive(bleWorker);
    }
    Serial.printf("NimBLE reset reason=%d\n",reason);
}
static void nativeHostTask(void*) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}
static bool initNativeBle() {
    esp_err_t err=esp_nimble_hci_and_controller_init();
    if (err != ESP_OK) { Serial.printf("NimBLE controller err=%s\n",esp_err_to_name(err)); return false; }
    nimble_port_init();
    ble_hs_cfg.sync_cb=nativeSync;
    ble_hs_cfg.reset_cb=nativeReset;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_svc_gap_device_name_set("LynraControl")) return false;
    nativeChars[0].uuid=&writeUuid.u;
    nativeChars[0].access_cb=nativeAccess;
    nativeChars[0].flags=BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP;
    nativeChars[1].uuid=&notifyUuid.u;
    nativeChars[1].access_cb=nativeAccess;
    nativeChars[1].flags=BLE_GATT_CHR_F_NOTIFY;
    nativeChars[1].val_handle=&notifyHandle;
    nativeServices[0].type=BLE_GATT_SVC_TYPE_PRIMARY;
    nativeServices[0].uuid=&serviceUuid.u;
    nativeServices[0].characteristics=nativeChars;
    int rc=ble_gatts_count_cfg(nativeServices);
    if (!rc) rc=ble_gatts_add_svcs(nativeServices);
    if (rc) { Serial.printf("NimBLE GATT rc=%d\n",rc); return false; }
    tx=&nativeTx;
    nimble_port_freertos_init(nativeHostTask);
    return true;
}
#else
class ReceiveCallbacks : public BLECharacteristicCallbacks
{
    void onWrite(BLECharacteristic *characteristic) override
    {
        if (!connected.load() || disconnectPending.load()) return;
        const std::string value = characteristic->getValue();
        BleRxPacket packet;
        if (value.size() > sizeof(packet.data)) return;
        packet.length = value.size();
        memcpy(packet.data, value.data(), packet.length);
        // No blocking or protocol work in BTC_TASK. No ACK on overflow.
        if (xQueueSend(rxQueue, &packet, 0) == pdPASS)
            xTaskNotifyGive(bleWorker);
    }
};

#endif

static void bleWorkerTask(void*)
{
    BleRxPacket packet;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        releaseIdlePause();
        for (;;) {
            if (disconnectPending.load()) {
                xQueueReset(rxQueue);
                if (!DeviceAccess::take(pdMS_TO_TICKS(1000))) {
                    vTaskDelay(pdMS_TO_TICKS(10));
                    continue;
                }
                Serial.println("BLE CLIENT DISCONNECTED");
                clearProductionTransfer();
#if defined(CONFIG_IDF_TARGET_ESP32)
                DisplayBle::reset();
#endif
                if (FirmwareUpdate::active()) fwAbort();
                DeviceApi::clearProgramRead(BLE_CHANNEL);
                DeviceApi::abortProgram(BLE_CHANNEL);
                DeviceApi::releaseTest(BLE_CHANNEL);
                DeviceApi::releaseManual(BLE_CHANNEL);
                unlockAccess();
                wifiInterfaceResume();
                transferPause = false;
                disconnectPending.store(false);
#if defined(CONFIG_BT_NIMBLE_ENABLED)
                startNativeAdvertising();
#else
                BLEDevice::startAdvertising();
#endif
                Serial.println("BLE ADVERTISING RESTARTED");
            }
            if (xQueueReceive(rxQueue, &packet, 0) != pdPASS) break;
            if (connected.load() && !disconnectPending.load())
                processPacket(std::string(reinterpret_cast<const char*>(packet.data), packet.length));
            releaseIdlePause();
        }
    }
}
bool bleInit()
{
    accessReady = DeviceAccess::init();

    if (!accessReady)
    {
        Serial.println("BLE TRANSFER MUTEX CREATE FAILED");
        return false;
    }
    rxQueue = xQueueCreate(8, sizeof(BleRxPacket));
    if (!rxQueue) return false;
    if (xTaskCreate(bleWorkerTask, "bleWorker", 12288, nullptr, 1, &bleWorker) != pdPASS) {
        vQueueDelete(rxQueue);
        rxQueue = nullptr;
        return false;
    }
#if defined(CONFIG_BT_NIMBLE_ENABLED)
    if (!initNativeBle()) return false;
#else
    BLEDevice::init("LynraControl");
    BLEServer *server = BLEDevice::createServer();
    if (server == nullptr)
        return false;
    server->setCallbacks(new ServerCallbacks());

    BLEService *service = server->createService(SERVICE_UUID);

    BLECharacteristic *rx = service->createCharacteristic(
        WRITE_UUID,
        BLECharacteristic::PROPERTY_WRITE |
            BLECharacteristic::PROPERTY_WRITE_NR);

    rx->setCallbacks(new ReceiveCallbacks());

    tx = service->createCharacteristic(
        NOTIFY_UUID,
        BLECharacteristic::PROPERTY_NOTIFY);

    tx->addDescriptor(new BLE2902());

    service->start();

    BLEAdvertising *advertising = BLEDevice::getAdvertising();
    advertising->addServiceUUID(SERVICE_UUID);
    advertising->start();
#endif

    Serial.println("LynraControl BLE ready");
    return true;
}
void bleLoop()
{
    if (!accessReady)
        return;

    if (!DeviceAccess::take(pdMS_TO_TICKS(10)))
        return;

    expireProductionTransfer();
#if defined(CONFIG_IDF_TARGET_ESP32)
    DisplayBle::expire(millis());
#endif
    DeviceApi::serviceManualTimeout();
    if (FirmwareUpdate::active() && (uint32_t)(millis()-fwLastMs)>FW_TIMEOUT_MS) fwAbort();

    if (restartPending && (uint32_t)(millis() - restartRequestedMs) >= 300)
    {
        unlockAccess();
        Serial.println("SYSTEM RESTART REQUESTED");
        ESP.restart();
        return;
    }

    DeviceApi::serviceProgramTimeout();

    unlockAccess();
}