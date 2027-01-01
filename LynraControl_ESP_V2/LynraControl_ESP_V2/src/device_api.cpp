#include "device_api.h"
#include "plc_manager.h"
#include <esp_timer.h>
#include <esp_system.h>
#include "device_config.h"
#include "plc_program_store.h"
#include "lynra_protocol.h"
#include <ArduinoJson.h>
#include <string.h>
#include <stdlib.h>
#include "device_identity.h"
#include "device_license.h"
#include "wifi_config_store.h"
#include "wifi_interface.h"
#include "program_identity.h"
namespace DeviceApi
{
    bool readInfo(DeviceInfo &info)
    {
        DeviceInfo result{};
        if (esp_efuse_mac_get_default(result.deviceId) != ESP_OK)
            return false;
        result.model = DeviceConfig::kModel;
        result.serial = DeviceConfig::kSerialNumber;
        result.firmware = DeviceConfig::kFirmwareVersion;
        result.hardware = DeviceConfig::kHardwareVersion;
        result.inputs = DeviceConfig::kInputCount;
        result.outputs = DeviceConfig::kOutputCount;
        info = result;
        return true;
    }
		bool readPairingCode(char *dest, size_t capacity)
		{
				const String &code = DeviceIdentity_PairingCode();

				if (!dest || capacity < 20 || code.length() != 19)
						return false;

				memcpy(dest, code.c_str(), 20);
				return true;
		}
		bool readWifiLicense()
		{
				return DeviceLicense_IsWifiEnabled();
		}
		uint8_t readWifiState()
{
    return static_cast<uint8_t>(wifiInterfaceGetState());
}
    uint8_t getState()
    {
        return plcGetStatus();
    }
    bool readIo(IoSnapshot &snapshot)
    {
        IoSnapshot result{};
        if (!plcReadIo(result.inputs, result.outputs, result.manual))
            return false;
        result.timeMs = static_cast<uint64_t>(esp_timer_get_time()) / 1000;
        snapshot = result;
        return true;
    }
		bool readLiveSnapshot(LiveSnapshot &snapshot)
		{
				LiveSnapshot result{};

				if (!plcReadSnapshot(result.state,
														 result.inputs,
														 result.outputs,
														 result.manual))
						return false;

				result.uptimeMs =
						static_cast<uint64_t>(esp_timer_get_time()) / 1000;

				snapshot = result;
				return true;
		}
    using DeviceAccess::Channel;
    struct Guard
    {
        bool held = DeviceAccess::take(pdMS_TO_TICKS(1000));
        ~Guard()
        {
            if (held)
                DeviceAccess::give();
        }
    };
    bool readIoSettings(IoSettings &settings) {
        Guard g;
        return g.held && DeviceConfig::readIoSettings(settings);
    }
    bool setIoSettings(Channel channel, const IoSettings &settings) {
        Guard g;
        if (!g.held || (channel != Channel::Ble && channel != Channel::Serial) ||
            DeviceAccess::currentLock() != DeviceAccess::Lock::None) return false;
        if (DeviceAccess::manualOwner() != Channel::None) return false;
        return DeviceConfig::saveIoSettings(settings) && plcApplyIoSettings(settings);
    }

    bool readRs232Events() { return DeviceConfig::rs232EventsEnabled(); }
    bool setRs232Events(Channel channel, bool enabled) {
        Guard g;
        if (!g.held || (channel != Channel::Ble && channel != Channel::Serial) ||
            DeviceAccess::currentLock() != DeviceAccess::Lock::None) return false;
        return DeviceConfig::saveRs232Events(enabled);
    }

		bool activateWifiLicense(Channel channel, const char *code)
		{
				Guard g;

				if (!g.held)
						return false;

				if (channel != Channel::Ble &&
						channel != Channel::Serial)
						return false;

				if (DeviceAccess::currentLock() != DeviceAccess::Lock::None)
						return false;

				if (!DeviceLicense_SaveWifiCode(code))
    return false;

if (!wifiInterfaceInit())
    Serial.println("WIFI TASK INIT FAILED");

return true;
		}
		bool saveWifiConfig(
    Channel channel,
    const char *ssid,
    const char *password)
{
    Guard g;

    if (!g.held)
        return false;

    if (channel != Channel::Ble &&
        channel != Channel::Serial)
        return false;

    if (DeviceAccess::currentLock() !=
        DeviceAccess::Lock::None)
        return false;

    if (!WifiConfig_Save(ssid, password))
    return false;

wifiInterfaceConfigChanged();

if (!wifiInterfaceInit())
    Serial.println("WIFI TASK INIT FAILED");

return true;
}
    bool run(Channel channel)
    {
        Guard g;
        return g.held && DeviceAccess::canControl(channel) &&
            (!DeviceConfig::commissioningHold() || channel==Channel::Ble) && plcRun();
    }
    bool stop(Channel channel)
    {
        Guard g;
        if (!g.held || channel==Channel::None) return false;
        if (DeviceAccess::currentLock()==DeviceAccess::Lock::Test) {
            if (!plcTestEnd()) return false;
            DeviceAccess::setLock(DeviceAccess::Lock::None,Channel::None);
            return true;
        }
        if (!DeviceAccess::canControl(channel)) return false;
        abortProgram(channel);
        plcStop();
        return plcGetStatus() == 0;
    }
    static bool testOwned(Channel channel) {
        return channel==Channel::Ble && DeviceAccess::currentLock()==DeviceAccess::Lock::Test &&
               DeviceAccess::lockOwner()==channel;
    }
    bool testBegin(Channel channel, PlcTestMode mode) {
        Guard g;
        if (!g.held || channel!=Channel::Ble || DeviceAccess::currentLock()!=DeviceAccess::Lock::None ||
            DeviceAccess::manualOwner()!=Channel::None || !plcTestBegin(mode)) return false;
        DeviceAccess::setLock(DeviceAccess::Lock::Test,channel);
        return true;
    }
    bool testRead(Channel channel, PlcTestSnapshot &snapshot) {
        Guard g;
        if (!g.held || channel!=Channel::Ble) return false;
        const bool owner=testOwned(channel);
        if (DeviceAccess::currentLock()!=DeviceAccess::Lock::None&&!owner) return false;
        if (!plcTestRead(snapshot,owner)) return false;
        if (owner && snapshot.mode==PlcTestMode::None)
            DeviceAccess::setLock(DeviceAccess::Lock::None,Channel::None);
        return true;
    }
    bool testSetInput(Channel channel,uint8_t index,uint8_t source) {
        Guard g;return g.held&&testOwned(channel)&&plcTestSetInput(index,source);
    }
    bool testSetOutput(Channel channel,uint8_t index,bool on) {
        Guard g;return g.held&&testOwned(channel)&&plcTestSetOutput(index,on);
    }
    bool testEnd(Channel channel) {
        Guard g;
        if (!g.held||!testOwned(channel)||!plcTestEnd())return false;
        DeviceAccess::setLock(DeviceAccess::Lock::None,Channel::None);return true;
    }
    void releaseTest(Channel channel) { testEnd(channel); }
    bool setManualMode(Channel channel, bool enabled)
    {
        Guard g;
        if (!g.held || !DeviceAccess::canManual(channel, enabled))
            return false;
        IoSettings settings{};
        if (!DeviceConfig::readIoSettings(settings)) return false;
        const uint32_t inputMask = channel == Channel::Wifi
            ? settings.cloudInputMask : 0xFFFFFFFFUL;
        // BLE and cloud manual inputs already feed the engine. Leave Q
        // under PLC control until an explicit manual output write; cloud
        // writes still require the corresponding cloudOutputMask bit.
        // Serial retains its existing policy.
        const uint32_t outputMask = (channel == Channel::Ble || channel == Channel::Wifi)
            ? 0U : 0xFFFFFFFFUL;
        if (!plcSetManualMode(enabled, inputMask, outputMask))
            return false;
        DeviceAccess::setManualOwner(enabled ? channel : Channel::None);
        return true;
    }
    static bool setManualIo(Channel channel, uint8_t index, bool on, bool output) {
        Guard g;
        if (!g.held || !DeviceAccess::canManual(channel, true) || DeviceAccess::manualOwner() == Channel::None || index >= (output ? DeviceConfig::kOutputCount : DeviceConfig::kInputCount)) return false;
        if (channel == Channel::Wifi) {
            IoSettings settings{};
            if (!DeviceConfig::readIoSettings(settings) || !((output ? settings.cloudOutputMask : settings.cloudInputMask) & (1UL << index))) return false;
        }
        if (!(output ? plcSetManualOutput(index, on) : plcSetManualInput(index, on))) return false;
        DeviceAccess::setManualOwner(channel);
        return true;
    }
    bool setInput(Channel channel, uint8_t index, bool on) { return setManualIo(channel, index, on, false); }
    bool setOutput(Channel channel, uint8_t index, bool on) { return setManualIo(channel, index, on, true); }
    ModbusWriteResult setModbusBatch(bool output, uint32_t mask, uint32_t values) {
        if (!DeviceAccess::take(pdMS_TO_TICKS(50))) return ModbusWriteResult::Busy;
        struct Release { ~Release() { DeviceAccess::give(); } } release;
        if (DeviceAccess::currentLock() != DeviceAccess::Lock::None) return ModbusWriteResult::Busy;
        IoSettings settings{};
        if (!DeviceConfig::readIoSettings(settings)) return ModbusWriteResult::Failed;
        const uint32_t owned = output ? settings.modbusOutputMask : settings.modbusInputMask;
        if (!mask || (mask & ~owned)) return ModbusWriteResult::Denied;
        return plcSetModbusBatch(output, mask, values) ? ModbusWriteResult::Ok : ModbusWriteResult::Failed;
    }
    bool setModbusInput(uint8_t index, bool on) {
        Guard g;
        return g.held && DeviceAccess::currentLock() == DeviceAccess::Lock::None && plcSetModbusInput(index, on);
    }
    bool setModbusOutput(uint8_t index, bool on) {
        Guard g;
        return g.held && DeviceAccess::currentLock() == DeviceAccess::Lock::None && plcSetModbusOutput(index, on);
    }
    bool refreshCloudManual()
    {
        Guard g;
        if (!g.held || !DeviceAccess::canManual(Channel::Wifi, true) ||
            DeviceAccess::manualOwner() != Channel::Wifi ||
            DeviceAccess::manualExpired()) return false;
        IoSnapshot snapshot{};
        if (!readIo(snapshot) || !snapshot.manual || DeviceAccess::manualExpired()) return false;
        DeviceAccess::refreshManual();
        return true;
    }

    void releaseManual(Channel channel)
    {
        Guard g;
        if (g.held && DeviceAccess::manualOwner() == channel && plcSetManualMode(false))
            DeviceAccess::setManualOwner(Channel::None);
    }
    void serviceManualTimeout()
    {
        Guard g;
        if (g.held && DeviceAccess::currentLock()==DeviceAccess::Lock::Test && !plcTestActive())
            DeviceAccess::setLock(DeviceAccess::Lock::None,Channel::None);
        if (g.held && DeviceAccess::manualExpired() && plcSetManualMode(false))
            DeviceAccess::setManualOwner(Channel::None);
    }
    bool readEvents(uint32_t cursor, IoEventBatch &batch) { return plcReadEvents(cursor, batch); }
    void readActionValues(uint8_t rule, uint8_t action, ActionValues &result) { plcReadActionValues(rule, action, result); }
    bool readRules(uint8_t *counts, size_t capacity, size_t &count) { return plcReadRules(counts, capacity, count); }

    namespace
    {
        uint8_t* programBuffer = nullptr;
        void releaseBuffer()
        {
            free(programBuffer);
            programBuffer = nullptr;
        }
				char activeProgramId[ProgramIdentity::kIdSize] = {};
        Channel uploadOwner = Channel::None, readOwner = Channel::None;
        uint32_t expectedSize = 0, expectedCRC = 0, received = 0, lastSeq = 0, lastMs = 0;
        size_t readSize = 0;
        uint32_t readLastMs = 0;
        bool hasSeq = false;
        bool uploadRunAfter = true;
        void abortLocked()
        {
            plcAbortProgramming();
            releaseBuffer();
            uploadOwner = Channel::None;
            hasSeq = false;
            DeviceAccess::setLock(DeviceAccess::Lock::None, Channel::None);
        }
    }
    bool programActive()
    {
        Guard g;
        return !g.held || uploadOwner != Channel::None;
    }
    bool programTransferOwned(Channel channel)
    {
        Guard g;
        return !g.held || uploadOwner == channel || readOwner == channel;
    }
    bool beginProgram(Channel channel, uint32_t size, uint32_t crc, bool runAfter)
    {
        Guard g;
        if (!g.held || channel == Channel::None || (!runAfter && (channel!=Channel::Ble || DeviceAccess::manualOwner()!=Channel::None)) || !size || size > PlcProgramStore::kMaxProgramSize ||
            (DeviceAccess::currentLock() != DeviceAccess::Lock::None && uploadOwner != channel))
            return false;
        // Allocate before changing PLC state; preserve an existing transfer on failure.
        uint8_t* next = static_cast<uint8_t*>(malloc(size));
        if (!next) return false;
        if (!plcBeginProgramming(runAfter)) {
            free(next);
            return false;
        }
        releaseBuffer();
        programBuffer = next;
        readOwner = Channel::None;
        readSize = 0;
        uploadOwner = channel;
        uploadRunAfter = runAfter;
        expectedSize = size;
        expectedCRC = crc;
        received = 0;
        hasSeq = false;
        lastMs = millis();
        DeviceAccess::setLock(DeviceAccess::Lock::Program, channel);
        Serial.printf("PROGRAM_BEGIN: SIZE=%lu CRC=%08lX\n", (unsigned long)size, (unsigned long)crc);
        return true;
    }
    bool appendProgram(Channel channel, uint32_t seq, const uint8_t *data, size_t size)
    {
        Guard g;
        if (!g.held || channel == Channel::None || uploadOwner != channel)
            return false;
        if (hasSeq && seq == lastSeq)
            return true;
        if (!data || size > expectedSize - received)
        {
            abortLocked();
            return false;
        }
        memcpy(programBuffer + received, data, size);
        received += size;
        lastSeq = seq;
        hasSeq = true;
        lastMs = millis();
        Serial.printf("PROGRAM_DATA: RECEIVED=%lu/%lu\n", (unsigned long)received, (unsigned long)expectedSize);
        return true;
    }
    bool finishProgram(Channel channel)
    {
        Guard g;
        if (!g.held || channel == Channel::None || uploadOwner != channel)
            return false;
        bool ok = false;
				char newProgramId[ProgramIdentity::kIdSize] = {};
        do
        {
            if (received != expectedSize || LynraProtocol::calculateCRC32(programBuffer, received) != expectedCRC)
                break;
            Serial.println("PROGRAM_END: CRC OK");
            ControlProgram program;
            {
                JsonDocument doc;
                if (deserializeJson(doc, programBuffer, received))
                    break;
                if (!program.fromJson(doc.as<JsonVariantConst>()))
                    break;
            } // Release JSON document before native conversion.
            String error;
            if (!program.validate(error))
                break;
            Serial.println("PROGRAM VALIDATION OK");
						if (!ProgramIdentity::calculate(
        programBuffer,
        received,
        newProgramId,
        sizeof(newProgramId)))
{
    Serial.println("PROGRAM ID: CALCULATION FAILED");
    break;
}
            Serial.printf(
                "HEAP: free=%u largest=%u min=%u\n",
                ESP.getFreeHeap(),
                ESP.getMaxAllocHeap(),
                ESP.getMinFreeHeap());
            if (!plcPreflightProgram(program) || !PlcProgramStore::prepare(programBuffer, received) || !PlcProgramStore::commit())
                break;
            Serial.println("PROGRAM FLASH COMMIT OK");
            releaseBuffer(); // Raw JSON is no longer needed after commit.
            ok = plcLoadProgram(program) && plcFinishProgramming(uploadRunAfter);
						if (ok)
{
    memcpy(activeProgramId,
           newProgramId,
           sizeof(activeProgramId));

    Serial.printf("PROGRAM ID: %s\n", activeProgramId);
}
else
{
    activeProgramId[0] = '\0';
}
        } while (false);
        if (!ok)
        {
            Serial.println("PROGRAM END FAILED - STOP");
            abortLocked();
        }
        else
        {
            releaseBuffer();
            uploadOwner = Channel::None;
            hasSeq = false;
            DeviceAccess::setLock(DeviceAccess::Lock::None, Channel::None);
            Serial.println("PROGRAM ACTIVATED");
        }
        return ok;
    }
    void abortProgram(Channel channel)
    {
        Guard g;
        if (g.held && channel != Channel::None && uploadOwner == channel)
            abortLocked();
    }
    void serviceProgramTimeout()
    {
        Guard g;
        if (g.held && uploadOwner != Channel::None && uint32_t(millis() - lastMs) > 10000)
        {
            abortLocked();
            Serial.println("PROGRAM TRANSFER TIMEOUT");
        }
        if (g.held && readOwner == Channel::Ble && uint32_t(millis()-readLastMs) >= 3000) {
            clearProgramRead(Channel::Ble);
            Serial.println("PROGRAM READ TIMEOUT/CLOSED");
        }
    }
    void clearProgramRead(Channel channel)
    {
        Guard g;
        if (g.held && channel != Channel::None && readOwner == channel)
        {
            releaseBuffer();
            readOwner = Channel::None;
            readSize = 0;
        }
    }
    bool programInfo(Channel channel, uint32_t &size, uint32_t &crc)
    {
        Guard g;
        size = crc = 0;
        if (!g.held || channel == Channel::None || DeviceAccess::currentLock() != DeviceAccess::Lock::None)
            return false;
        releaseBuffer();
        readOwner = Channel::None;
        readSize = 0;
        size_t length = 0;
        if (!PlcProgramStore::programSize(length)) return true;
        programBuffer = static_cast<uint8_t*>(malloc(length));
        if (!programBuffer) return false;
        if (!PlcProgramStore::load(programBuffer, length, readSize)) {
            releaseBuffer();
            readSize = 0;
            return true;
        }
        readOwner = channel;
        readLastMs = millis();
        size = readSize;
        crc = LynraProtocol::calculateCRC32(programBuffer, readSize);
        return true;
    }
    size_t programChunk(Channel channel, uint32_t offset, uint8_t *dest, size_t capacity)
    {
        Guard g;
        if (!g.held || channel == Channel::None || readOwner != channel || DeviceAccess::currentLock() != DeviceAccess::Lock::None || !dest || offset >= readSize)
            return 0;
        size_t n = readSize - offset;
        if (n > capacity)
            n = capacity;
        memcpy(dest, programBuffer + offset, n);
        readLastMs = millis();
        return n;
    }
		
bool readProgramRevision(uint32_t &revision)
{
    return plcReadProgramRevision(revision);
}		
bool setActiveProgramId(const char* id)
{
    Guard g;

    if (!g.held || !id || strlen(id) != 64)
        return false;

    memcpy(activeProgramId, id,
           ProgramIdentity::kIdSize);

    return true;
}

bool readActiveProgramId(char* dest, size_t capacity)
{
    Guard g;

    if (!g.held || !dest ||
        capacity < ProgramIdentity::kIdSize ||
        activeProgramId[0] == '\0')
        return false;

    memcpy(dest, activeProgramId,
           ProgramIdentity::kIdSize);

    return true;
}
bool readProgramSnapshot(
    uint8_t* destination,
    size_t capacity,
    size_t& length,
    const char* expectedProgramId)
{
    length = 0;

    Guard g;

    if (!g.held ||
        !destination ||
        !expectedProgramId ||
        activeProgramId[0] == '\0' ||
        DeviceAccess::currentLock() !=
            DeviceAccess::Lock::None)
        return false;

    if (strcmp(activeProgramId, expectedProgramId) != 0)
        return false;

    if (!PlcProgramStore::load(
            destination, capacity, length))
        return false;

    char actualId[ProgramIdentity::kIdSize] = {};

    if (!ProgramIdentity::calculate(
            destination, length,
            actualId, sizeof(actualId)) ||
        strcmp(actualId, expectedProgramId) != 0)
    {
        length = 0;
        return false;
    }

    return true;
}

}
