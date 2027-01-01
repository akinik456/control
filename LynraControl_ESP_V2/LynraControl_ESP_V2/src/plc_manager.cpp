#include "plc_manager.h"
#include "device_config.h"
#include "hardware_profile.h"
#include "plc_native/lynra_PLC_engine.h"

#include <Arduino.h>
#include <esp_timer.h>
#include "plc_adapter.h"
#include "rtc_service.h"
#include <vector>
#include <string.h>
#include <stdlib.h>

static LynraPlcEngine *nativeEngine = nullptr;
static SemaphoreHandle_t plcMutex = nullptr;

enum class PlcState
{
    Stop,
    Programming,
    Run,
    Test
};

static PlcState plcState = PlcState::Stop;
static bool programLoaded = false;
static bool programHasRtc = false;
static uint32_t lastRtcFault = 0;
static bool programHasAnalog = false;
static uint32_t lastAnalogFault = 0;
// Acquisition parameters copied only after a successful native load.
static uint8_t analogType = LYNRA_ANALOG_4_20MA;
static int64_t analogMin = 0, analogMax = 0;
static bool analogConfigured = false;
static uint8_t analogDecimals = 0;
static char analogUnit[49] = {};
static bool benchAnalogValid = false;
static int32_t benchAnalogRaw = 0;

// No physical ADC is implemented in this preparation. Never synthesize samples in RUN.
static bool analogHardwareReady() { return false; }
static void clearAnalogBenchLocked() { benchAnalogValid = false; benchAnalogRaw = 0; }

static uint32_t programRevision = 0;



static bool functionCapture = false;
static constexpr uint32_t SYSTEM_EVENT_CAPACITY = 64;
static PlcSystemEvent *systemRing = nullptr;
static uint64_t systemNext = 1;
static uint32_t systemCount = 0;

// Caller holds plcMutex; no UART or allocation here.
static void recordSystemLocked(PlcSystemEventType type, uint32_t value) {
    if (!functionCapture) return;
    systemRing[(systemNext - 1) % SYSTEM_EVENT_CAPACITY] = {
        static_cast<uint64_t>(esp_timer_get_time()) / 1000, value, type};
    ++systemNext;
    if (systemCount < SYSTEM_EVENT_CAPACITY) ++systemCount;
}

static void setStateLocked(PlcState state) {
    if (plcState == state) return;
    plcState = state;
    recordSystemLocked(PlcSystemEventType::State, static_cast<uint32_t>(state));
}

bool plcReadSystemEvents(uint64_t cursor, PlcSystemEventBatch &batch, bool latestOnLoss) {
    if (!plcMutex || xSemaphoreTake(plcMutex, pdMS_TO_TICKS(10)) != pdTRUE) return false;
    const uint64_t oldest = systemNext - systemCount;
    batch.lost = cursor != 0 && (cursor < oldest || cursor > systemNext);
    batch.first = cursor == 0 || batch.lost ? oldest : cursor;
    if (batch.lost && latestOnLoss) batch.first = systemNext - (systemNext != oldest ? 1 : 0);
    const uint64_t available = systemNext - batch.first;
    batch.count = available > 10 ? 10 : static_cast<uint8_t>(available);
    for (uint8_t j = 0; j < batch.count; ++j)
        batch.records[j] = systemRing[(batch.first + j - 1) % SYSTEM_EVENT_CAPACITY];
    batch.next = batch.first + batch.count;
    xSemaphoreGive(plcMutex);
    return true;
}

static bool manualMode = false;
static CommissioningTest testSession;
static DeviceConfig::IoSettings ioSettings{};
static uint32_t modbusInputs = 0, modbusOutputs = 0;
static uint32_t manualInputs = 0, manualOutputs = 0;
static uint32_t manualInputMask = 0, manualOutputMask = 0;
static uint32_t allInputs() { return DeviceConfig::kInputCount >= 32 ? UINT32_MAX : (uint32_t(1) << DeviceConfig::kInputCount) - 1; }
static uint32_t allOutputs() { return DeviceConfig::kOutputCount >= 32 ? UINT32_MAX : (uint32_t(1) << DeviceConfig::kOutputCount) - 1; }
static uint32_t mergeBits(uint32_t base, uint32_t values, uint32_t mask) {
    return (base & ~mask) | (values & mask);
}
static uint32_t effectiveInputsLocked() {
    uint32_t mask = HardwareProfile::readInputs();
    if (testSession.active()) return testSession.effective(mask);
    mask = mergeBits(mask, modbusInputs, ioSettings.modbusInputMask);
    return manualMode ? mergeBits(mask, manualInputs, manualInputMask & ~ioSettings.modbusInputMask) : mask;
}
static uint32_t actualOutputsLocked() {
    return HardwareProfile::readOutputs();
}
static void applyOutputsLocked() {
    // The only physical output writer: commissioning takes absolute precedence.
    if (testSession.active()) {
        HardwareProfile::writeOutputs(testSession.drive(millis()) & allOutputs());
        return;
    }
    if (DeviceConfig::commissioningHold()) {
        HardwareProfile::writeOutputs(0);
        return;
    }
    uint32_t mask = nativeEngine && plcState == PlcState::Run ? lynra_plc_get_outputs(nativeEngine) : 0;
    mask = mergeBits(mask, modbusOutputs, ioSettings.modbusOutputMask);
    if (manualMode) mask = mergeBits(mask, manualOutputs, manualOutputMask & ~ioSettings.modbusOutputMask);
    HardwareProfile::writeOutputs(mask);
}
bool plcApplyIoSettings(const DeviceConfig::IoSettings &settings) {
    if (!DeviceConfig::validIoSettings(settings) || !plcMutex || xSemaphoreTake(plcMutex, portMAX_DELAY) != pdTRUE) return false;
    if (testSession.active()) { xSemaphoreGive(plcMutex); return false; }
    modbusInputs &= settings.modbusInputMask & ioSettings.modbusInputMask;
    modbusOutputs &= settings.modbusOutputMask & ioSettings.modbusOutputMask;
    ioSettings = settings;
    applyOutputsLocked();
    xSemaphoreGive(plcMutex);
    return true;
}
bool plcSetManualMode(bool enabled, uint32_t inputMask, uint32_t outputMask) {
    if (!plcMutex || xSemaphoreTake(plcMutex, portMAX_DELAY) != pdTRUE) return false;
    if (testSession.active() || (enabled && DeviceConfig::commissioningHold())) {
        xSemaphoreGive(plcMutex); return false;
    }
    if (enabled) {
        inputMask &= allInputs() & ~ioSettings.modbusInputMask;
        outputMask &= allOutputs() & ~ioSettings.modbusOutputMask;
        manualInputs = mergeBits(manualInputs, effectiveInputsLocked(), inputMask & ~manualInputMask);
        manualOutputs = mergeBits(manualOutputs, actualOutputsLocked(), outputMask & ~manualOutputMask);
        manualInputMask |= inputMask;
        manualOutputMask |= outputMask;
    } else {
        manualInputMask = manualOutputMask = 0;
    }
    if (manualMode != enabled) {
        manualMode = enabled;
        recordSystemLocked(PlcSystemEventType::Manual, enabled ? 1U : 0U);
    }
    applyOutputsLocked();
    xSemaphoreGive(plcMutex);
    return true;
}
static bool writeIo(bool output, bool modbus, uint8_t index, bool on) {
    if (index >= (output ? DeviceConfig::kOutputCount : DeviceConfig::kInputCount) || !plcMutex || xSemaphoreTake(plcMutex, portMAX_DELAY) != pdTRUE) return false;
    const uint32_t bit = 1UL << index;
    const bool owned = ((output ? ioSettings.modbusOutputMask : ioSettings.modbusInputMask) & bit) != 0;
    const bool accepted = !testSession.active() && !DeviceConfig::commissioningHold() && (modbus ? owned : manualMode);
    if (accepted) {
        uint32_t &value = owned ? (output ? modbusOutputs : modbusInputs) : (output ? manualOutputs : manualInputs);
        value = mergeBits(value, on ? bit : 0, bit);
        if (!owned) (output ? manualOutputMask : manualInputMask) |= bit;
        if (output) applyOutputsLocked();
    }
    xSemaphoreGive(plcMutex);
    return accepted;
}
bool plcSetModbusBatch(bool output, uint32_t mask, uint32_t values) {
    if (!mask || !plcMutex || xSemaphoreTake(plcMutex, portMAX_DELAY) != pdTRUE) return false;
    const uint32_t owned = output ? ioSettings.modbusOutputMask : ioSettings.modbusInputMask;
    const bool accepted = !testSession.active() && !DeviceConfig::commissioningHold() && (mask & ~owned) == 0;
    if (accepted) {
        uint32_t &target = output ? modbusOutputs : modbusInputs;
        target = mergeBits(target, values, mask);
        if (output) applyOutputsLocked();
    }
    xSemaphoreGive(plcMutex);
    return accepted;
}
bool plcSetManualInput(uint8_t index, bool on) { return writeIo(false, false, index, on); }
bool plcSetManualOutput(uint8_t index, bool on) { return writeIo(true, false, index, on); }
bool plcSetModbusInput(uint8_t index, bool on) { return writeIo(false, true, index, on); }
bool plcSetModbusOutput(uint8_t index, bool on) { return writeIo(true, true, index, on); }

static void endTestLocked() {
    if (!testSession.active()) return;
    testSession.end();
    clearAnalogBenchLocked();
    setStateLocked(PlcState::Stop);
    if (nativeEngine) lynra_plc_reset(nativeEngine);
    applyOutputsLocked();
}
static void expireTestLocked() {
    if (testSession.expired(millis())) endTestLocked();
}
bool plcTestBegin(PlcTestMode mode) {
    if (!plcMutex || !DeviceConfig::hardwareReady() ||
        xSemaphoreTake(plcMutex, pdMS_TO_TICKS(1000)) != pdTRUE) return false;
    expireTestLocked();
    bool ok = nativeEngine && plcState == PlcState::Stop && !manualMode &&
        mode >= PlcTestMode::Inputs && mode <= PlcTestMode::Program &&
        (mode != PlcTestMode::Program || programLoaded);
    // Persist before arming any test, so a reset cannot auto-start the program.
    if (ok) ok=DeviceConfig::setCommissioningHold(true);
    if (ok) {
        modbusInputs=modbusOutputs=manualInputs=manualOutputs=0;
        manualInputMask=manualOutputMask=0;
        lynra_plc_reset(nativeEngine);
        lastRtcFault=0;
        lastAnalogFault=0;
        clearAnalogBenchLocked();
        ok=testSession.begin(mode,millis());
        if (ok) setStateLocked(PlcState::Test);
        applyOutputsLocked();
    }
    xSemaphoreGive(plcMutex);
    return ok;
}
bool plcTestEnd() {
    if (!plcMutex || xSemaphoreTake(plcMutex,pdMS_TO_TICKS(1000))!=pdTRUE)return false;
    endTestLocked();
    const bool done=!testSession.active();
    xSemaphoreGive(plcMutex); return done;
}
bool plcTestActive() {
    if (!plcMutex || xSemaphoreTake(plcMutex,pdMS_TO_TICKS(10))!=pdTRUE)return true;
    expireTestLocked(); const bool result=testSession.active();
    xSemaphoreGive(plcMutex);return result;
}
bool plcTestRead(PlcTestSnapshot &snapshot,bool refresh) {
    if (!plcMutex || xSemaphoreTake(plcMutex,pdMS_TO_TICKS(10))!=pdTRUE)return false;
    expireTestLocked();
    if (refresh && testSession.active()) testSession.touch(millis());
    snapshot={};
    snapshot.mode=testSession.mode();
    snapshot.hold=DeviceConfig::commissioningHold();
    snapshot.physicalInputs=HardwareProfile::readInputs() & allInputs();
    snapshot.effectiveInputs=testSession.active()?testSession.effective(snapshot.physicalInputs):snapshot.physicalInputs;
    snapshot.physicalOutputs=actualOutputsLocked() & allOutputs();
    snapshot.forceMask=testSession.forceMask();
    snapshot.forceValues=testSession.forceValues();
    if (nativeEngine && testSession.mode()==PlcTestMode::Program) {
        snapshot.programOutputs=lynra_plc_get_outputs(nativeEngine);
        snapshot.markers=lynra_plc_get_markers(nativeEngine);
    }
    xSemaphoreGive(plcMutex);return true;
}
bool plcTestSetInput(uint8_t index,uint8_t source) {
    if (!plcMutex || xSemaphoreTake(plcMutex,pdMS_TO_TICKS(1000))!=pdTRUE)return false;
    expireTestLocked();
    const bool ok=testSession.setInput(index,source,DeviceConfig::kInputCount,millis());
    xSemaphoreGive(plcMutex);return ok;
}
// Called only by the BLE commissioning owner (or host test). No legacy manual path.
bool plcTestSetAnalogRaw(bool valid, int32_t raw) {
#if defined(LYNRA_ANALOG_BENCH) && LYNRA_ANALOG_BENCH
    if (!plcMutex || xSemaphoreTake(plcMutex,pdMS_TO_TICKS(1000)) != pdTRUE) return false;
    expireTestLocked();
    const bool ok = nativeEngine && programHasAnalog && plcState == PlcState::Test &&
        testSession.mode() == PlcTestMode::Program && testSession.touch(millis());
    if (ok) { benchAnalogValid=valid; benchAnalogRaw=valid ? raw : 0; }
    xSemaphoreGive(plcMutex);
    return ok;
#else
    (void)valid; (void)raw;
    return false;
#endif
}
bool plcReadAnalogSnapshot(PlcAnalogSnapshot &s) {
    if (!plcMutex || xSemaphoreTake(plcMutex,pdMS_TO_TICKS(1000)) != pdTRUE) return false;
    expireTestLocked();
    s = PlcAnalogSnapshot{};
    s.configured = analogConfigured;
    s.used = programHasAnalog;
    s.test = testSession.mode() == PlcTestMode::Program;
    s.hardwareReady = analogHardwareReady();
#if defined(LYNRA_ANALOG_BENCH) && LYNRA_ANALOG_BENCH
    s.benchEnabled = true;
#endif
    if (s.configured) {
        s.type = analogType; s.decimals = analogDecimals;
        s.minimum = analogMin; s.maximum = analogMax;
        memcpy(s.unit, analogUnit, sizeof(s.unit));
        if (s.test && benchAnalogValid) {
            s.present = true; s.raw = benchAnalogRaw;
            s.valid = lynra_analog_scale_raw(analogType, s.raw, analogMin, analogMax, &s.scaled);
            if (!s.valid) s.scaled = 0;
        }
    }
    xSemaphoreGive(plcMutex); return true;
}
bool plcTestSetOutput(uint8_t index,bool on) {
    if (!plcMutex || xSemaphoreTake(plcMutex,pdMS_TO_TICKS(1000))!=pdTRUE)return false;
    expireTestLocked();
    const bool ok=testSession.setOutput(index,on,DeviceConfig::kOutputCount,millis());
    if (ok) applyOutputsLocked();
    xSemaphoreGive(plcMutex);return ok;
}

using DeviceData::IoEvent;
static IoEvent ioRing[256];
static uint32_t ioNext = 1;
static uint32_t ioCount = 0;
static constexpr uint64_t EVENT_RECORD_PERIOD_MS = 100;
static_assert(sizeof(IoEvent) == 16, "IO event size");

// Caller holds plcMutex. Capture effective inputs and actual outputs.
static void recordIoLocked()
{
    IoEvent e = {static_cast<uint64_t>(esp_timer_get_time()) / 1000, 0, 0};
    e.inputs = effectiveInputsLocked();
    e.outputs = actualOutputsLocked();
    if (ioCount) {
        const IoEvent &last = ioRing[(ioNext - 2) & 255];
        if (last.inputs == e.inputs && last.outputs == e.outputs) return;
        if (e.ms - last.ms < EVENT_RECORD_PERIOD_MS) return;
    }
    ioRing[(ioNext - 1) & 255] = e;
    ++ioNext;
    if (ioCount < 256) ++ioCount;
}

bool plcReadEvents(uint32_t cursor, DeviceData::IoEventBatch &batch)
{
    if (!plcMutex || xSemaphoreTake(plcMutex, pdMS_TO_TICKS(10)) != pdTRUE) return false;
    recordIoLocked();
    const uint32_t oldest = ioNext - ioCount;
    batch.first = cursor == 0 ? ioNext - 1 : cursor;
    batch.lost = cursor != 0 && (ioNext - cursor > ioCount);
    if (batch.lost) batch.first = oldest;
    const uint32_t available = ioNext - batch.first;
    batch.count = available > 10 ? 10 : static_cast<uint8_t>(available);
    for (uint8_t j = 0; j < batch.count; ++j)
        batch.records[j] = ioRing[(batch.first + j - 1) & 255];
    xSemaphoreGive(plcMutex);
    return true;
}

// Function events: callback runs synchronously under plcMutex during scan.
static constexpr uint32_t FUNCTION_EVENT_CAPACITY = 256;
static PlcFunctionEvent *functionRing = nullptr;
static uint64_t functionNext = 1;
static uint32_t functionCount = 0;
// Per-action capture limit; zero means no event recorded yet (time + 1).
using FunctionLastRow = uint64_t[LYNRA_PLC_MAX_ACTIONS];
static FunctionLastRow *functionLast = nullptr;

static void recordFunctionEvent(void *, const LynraEvent *event)
{
    if (!functionCapture || !functionLast || !functionRing || !event) return;
    if (event->rule_index >= LYNRA_PLC_MAX_RULES || event->action_index >= LYNRA_PLC_MAX_ACTIONS) return;
    auto &last = functionLast[event->rule_index][event->action_index];
    const uint64_t now = event->time_ms + 1;
    if (last && now - last < EVENT_RECORD_PERIOD_MS) return;
    last = now;
    PlcFunctionEvent &slot = functionRing[(functionNext - 1) % FUNCTION_EVENT_CAPACITY];
    slot.event = *event;
    slot.programRevision = programRevision;
    ++functionNext;
    if (functionCount < FUNCTION_EVENT_CAPACITY) ++functionCount;
}

bool plcSetFunctionEventCapture(bool enabled)
{
    if (!plcMutex || xSemaphoreTake(plcMutex, pdMS_TO_TICKS(10)) != pdTRUE) return false;
    bool ok = nativeEngine != nullptr;
    if (ok && enabled != functionCapture) {
        if (enabled) {
            auto *newRing = static_cast<PlcFunctionEvent *>(malloc(FUNCTION_EVENT_CAPACITY * sizeof(PlcFunctionEvent)));
            auto *newLast = static_cast<FunctionLastRow *>(calloc(LYNRA_PLC_MAX_RULES, sizeof(FunctionLastRow)));
            auto *newSystem = static_cast<PlcSystemEvent *>(malloc(SYSTEM_EVENT_CAPACITY * sizeof(PlcSystemEvent)));
            if (!newRing || !newLast || !newSystem) {
                free(newRing);
                free(newLast);
                free(newSystem);
                ok = false;
            } else {
                functionRing = newRing;
                functionLast = newLast;
                systemRing = newSystem;
                functionCount = 0;
                systemCount = 0;
                functionCapture = true;
                lynra_plc_set_event_callback(nativeEngine, recordFunctionEvent, nullptr);
            }
        } else {
            lynra_plc_set_event_callback(nativeEngine, nullptr, nullptr);
            functionCapture = false;
            functionCount = 0;
            systemCount = 0;
            free(functionRing);
            free(functionLast);
            free(systemRing);
            functionRing = nullptr;
            functionLast = nullptr;
            systemRing = nullptr;
        }
    }
    xSemaphoreGive(plcMutex);
    return ok;
}

bool plcReadFunctionEvents(uint64_t cursor, PlcFunctionEventBatch &batch, bool latestOnLoss)
{
    if (!plcMutex || xSemaphoreTake(plcMutex, pdMS_TO_TICKS(10)) != pdTRUE) return false;
    const uint64_t oldest = functionNext - functionCount;
    batch.lost = cursor != 0 && (cursor < oldest || cursor > functionNext);
    batch.first = cursor == 0 || batch.lost ? oldest : cursor;
    if (batch.lost && latestOnLoss) batch.first = functionNext - (functionNext != oldest ? 1 : 0);
    const uint64_t available = functionNext - batch.first;
    batch.count = available > 10 ? 10 : static_cast<uint8_t>(available);
    for (uint8_t j = 0; j < batch.count; ++j)
        batch.records[j] = functionRing[(batch.first + j - 1) % FUNCTION_EVENT_CAPACITY];
    batch.next = batch.first + batch.count;
    xSemaphoreGive(plcMutex);
    return true;
}

bool plcInit()
{
    plcMutex = xSemaphoreCreateMutex();

    if (plcMutex == nullptr)
    {
        Serial.println("PLC MUTEX CREATE FAILED");
        return false;
    }
    nativeEngine = lynra_plc_create();

    if (nativeEngine == nullptr)
    {
        Serial.println("NATIVE ENGINE CREATE FAILED");
        return false;
    }

    if (!HardwareProfile::init()) return false;

    Serial.println("PLC ENGINE AND GPIO READY");
    return true;
}
static bool plcRunInternal(bool startup)
{
    if (!DeviceConfig::hardwareReady() || plcMutex == nullptr)
        return false;

    if (xSemaphoreTake(plcMutex, pdMS_TO_TICKS(1000)) != pdTRUE)
    {
        Serial.println("PLC RUN: MUTEX TIMEOUT");
        return false;
    }

    bool success = false;

    if (nativeEngine != nullptr &&
        programLoaded &&
        (!programHasAnalog || analogHardwareReady()) &&
        plcState != PlcState::Programming && plcState != PlcState::Test &&
        (!startup || !DeviceConfig::commissioningHold()) &&
        (startup || DeviceConfig::setCommissioningHold(false)))
    {
        lynra_plc_reset(nativeEngine);
        setStateLocked(PlcState::Run);
        if (startup) lynra_plc_signal_startup(nativeEngine);

        Serial.println("PLC STATE: RUN");
        success = true;
    }
    else
    {
        Serial.println("PLC RUN REJECTED");
    }

    xSemaphoreGive(plcMutex);

    return success;
}
bool plcRun() { return plcRunInternal(false); }
bool plcRunAtBoot() { return plcRunInternal(true); }

void plcStop()
{
    if (plcMutex == nullptr)
        return;

    if (xSemaphoreTake(plcMutex, pdMS_TO_TICKS(1000)) != pdTRUE)
    {
        Serial.println("PLC STOP: MUTEX TIMEOUT");
        return;
    }

    endTestLocked();
    setStateLocked(PlcState::Stop);

    if (nativeEngine != nullptr)
        lynra_plc_reset(nativeEngine);

    applyOutputsLocked();

    recordIoLocked();
    xSemaphoreGive(plcMutex);

    Serial.println("PLC STATE: STOP");
}
void plcLoop()
{
    if (plcMutex == nullptr)
        return;

    if (xSemaphoreTake(plcMutex, pdMS_TO_TICKS(10)) != pdTRUE)
        return;

    expireTestLocked();
    if (nativeEngine != nullptr && (plcState == PlcState::Run ||
        (plcState == PlcState::Test && testSession.mode()==PlcTestMode::Program)))
    {
        const uint32_t inputMask = effectiveInputsLocked();

        const int64_t scanStartUs = esp_timer_get_time();
        const uint64_t nowMs = static_cast<uint64_t>(scanStartUs) / 1000;
        if (programHasAnalog) {
            LynraAnalogFrame frame{};
            // Future ADC acquisition plugs in here; no physical raw values before PCB.
            if (plcState == PlcState::Test && testSession.mode() == PlcTestMode::Program &&
                benchAnalogValid &&
                lynra_analog_scale_raw(analogType, benchAnalogRaw, analogMin, analogMax, &frame.values[0])) {
                frame.valid_mask = 1;
            }
            if (programHasRtc) {
                const auto clock = RtcService::snapshot();
                lynra_plc_scan_ex(nativeEngine, nowMs, inputMask, &clock.now, &clock.location, &frame);
            } else {
                lynra_plc_scan_ex(nativeEngine, nowMs, inputMask, nullptr, nullptr, &frame);
            }
            const uint32_t faults = lynra_plc_get_analog_fault_mask(nativeEngine);
            if (faults != lastAnalogFault) {
                lastAnalogFault = faults;
                Serial.printf("[ANALOG] RULE FAULT MASK=%08lX\n", (unsigned long)faults);
            }
        } else if (programHasRtc) {
            const auto clock = RtcService::snapshot();
            lynra_plc_scan_rtc(nativeEngine, nowMs, inputMask, &clock.now, &clock.location);
        } else lynra_plc_scan(nativeEngine, nowMs, inputMask);

        if (programHasRtc) {
            const uint32_t faults = lynra_plc_get_rtc_fault_mask(nativeEngine);
            if (faults != lastRtcFault) {
                lastRtcFault = faults;
                Serial.printf("[RTC] RULE FAULT MASK=%08lX\n", (unsigned long)faults);
            }
        }

        const uint32_t elapsedUs = static_cast<uint32_t>(esp_timer_get_time() - scanStartUs);
        static uint32_t peakScanUs = 0;
        if (elapsedUs > peakScanUs) peakScanUs = elapsedUs;
        const uint32_t outputMask =
            lynra_plc_get_outputs(nativeEngine);

        static uint32_t lastLog = 0;
        if (millis() - lastLog >= 1000)
        {
            lastLog = millis();
            Serial.printf("PLC DEBUG: IN=%08lX OUT=%08lX M=%08lX SCAN_MAX_US=%lu\n",
                          (unsigned long)inputMask,
                          (unsigned long)outputMask,
                          (unsigned long)lynra_plc_get_markers(nativeEngine),
                          (unsigned long)peakScanUs);
            peakScanUs = 0;
        }


    }

    applyOutputsLocked();
    recordIoLocked();
    xSemaphoreGive(plcMutex);
}
uint8_t plcGetStatus()
{
    switch (plcState)
    {
    case PlcState::Stop:
        return 0;
    case PlcState::Programming:
        return 1;
    case PlcState::Run:
        return 2;
    case PlcState::Test:
        return 3;
    }
    return 0;
}
// Validate adapter output and C-engine limits without changing the active engine.
bool plcPreflightProgram(const ControlProgram &program)
{
    String error;
    std::vector<LynraRule> rules;
    std::vector<LynraRtcBinding> rtcBindings;
    std::vector<LynraAnalogBinding> analogBindings;
    if (!plcConvertProgram(program, rules, rtcBindings, analogBindings, error))
    {
        Serial.printf("PLC PREFLIGHT FAILED: %s\n", error.c_str());
        return false;
    }
    if (plcMutex == nullptr ||
        xSemaphoreTake(plcMutex, pdMS_TO_TICKS(1000)) != pdTRUE)
        return false;
    const bool ready = nativeEngine != nullptr &&
                       plcState == PlcState::Programming;
    xSemaphoreGive(plcMutex);
    return ready;
}

bool plcLoadProgram(const ControlProgram &program)
{
    String error;
    std::vector<LynraRule> rules;
    std::vector<LynraRtcBinding> rtcBindings;
    std::vector<LynraAnalogBinding> analogBindings;

    Serial.printf("[PLC MEM] CONVERT BEFORE free=%u largest=%u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    if (!plcConvertProgram(program, rules, rtcBindings, analogBindings, error))
    {
        Serial.printf("PLC ADAPTER ERROR: %s\n", error.c_str());
        return false;
    }

    Serial.printf("[PLC MEM] CONVERT OK rules=%u vector_bytes=%u free=%u largest=%u\n", (unsigned)rules.size(), (unsigned)(rules.capacity()*sizeof(LynraRule)), ESP.getFreeHeap(), ESP.getMaxAllocHeap());

    if (plcMutex == nullptr)
        return false;

    if (xSemaphoreTake(plcMutex, pdMS_TO_TICKS(1000)) != pdTRUE)
    {
        Serial.println("PLC MUTEX TIMEOUT");
        return false;
    }

    bool success = false;

    if (nativeEngine != nullptr && !testSession.active())
    {
        success = lynra_plc_load_rules_ex(nativeEngine, rules.data(), rules.size(),
                                          rtcBindings.data(), rtcBindings.size(),
                                          analogBindings.data(), analogBindings.size());

        if (success)
        {
            programLoaded = true;
            programHasRtc = !rtcBindings.empty();
            programHasAnalog = !analogBindings.empty();
            analogType = program.analogInput.type;
            analogMin = program.analogInput.engineeringMin;
            analogMax = program.analogInput.engineeringMax;
            analogConfigured = program.analogInput.configured;
            analogDecimals = program.analogInput.decimals;
            memset(analogUnit, 0, sizeof(analogUnit));
            if (analogConfigured) strncpy(analogUnit, program.analogInput.unit.c_str(), sizeof(analogUnit)-1);
            clearAnalogBenchLocked();
            lastAnalogFault = 0;
            lastRtcFault = 0;
						++programRevision;
            if (functionLast)
                memset(functionLast, 0, LYNRA_PLC_MAX_RULES * sizeof(FunctionLastRow));
            recordSystemLocked(PlcSystemEventType::ProgramRevision, programRevision);

            Serial.printf("PLC PROGRAM LOADED: %u rules\n",
                          (unsigned)rules.size());
        }
        else
        {
            Serial.println("PLC LOAD FAILED");
        }
    }

    xSemaphoreGive(plcMutex);

    return success;
}
bool plcBeginProgramming(bool runAfter)
{
    if (plcMutex == nullptr)
        return false;

    if (xSemaphoreTake(plcMutex, pdMS_TO_TICKS(1000)) != pdTRUE)
    {
        Serial.println("PLC BEGIN PROGRAMMING: MUTEX TIMEOUT");
        return false;
    }

    bool success = false;

    if (nativeEngine != nullptr && !testSession.active() &&
        (runAfter || (!manualMode && DeviceConfig::setCommissioningHold(true))))
    {
        if (!runAfter) modbusOutputs=manualOutputs=0;
        setStateLocked(PlcState::Programming);

        applyOutputsLocked();

        Serial.println("PLC STATE: PROGRAMMING");
        success = true;
    }

    recordIoLocked();
    xSemaphoreGive(plcMutex);

    return success;
}
void plcAbortProgramming()
{
    if (plcMutex == nullptr)
        return;

    if (xSemaphoreTake(plcMutex, pdMS_TO_TICKS(1000)) != pdTRUE)
    {
        Serial.println("PLC ABORT: MUTEX TIMEOUT");
        return;
    }

    if (plcState == PlcState::Programming)
    {
        setStateLocked(PlcState::Stop);

        if (nativeEngine != nullptr)
            lynra_plc_reset(nativeEngine);

        applyOutputsLocked();

        Serial.println("PLC PROGRAMMING ABORTED - STATE: STOP");
    }

    recordIoLocked();
    xSemaphoreGive(plcMutex);
}
bool plcFinishProgramming(bool runAfter)
{
    if (plcMutex == nullptr)
        return false;

    if (xSemaphoreTake(plcMutex, pdMS_TO_TICKS(1000)) != pdTRUE)
    {
        Serial.println("PLC FINISH: MUTEX TIMEOUT");
        return false;
    }

    bool success = false;

    if (nativeEngine != nullptr &&
        plcState == PlcState::Programming &&
        programLoaded)
    {
        lynra_plc_reset(nativeEngine);
        const bool run = runAfter && !DeviceConfig::commissioningHold() &&
            (!programHasAnalog || analogHardwareReady());
        setStateLocked(run ? PlcState::Run : PlcState::Stop);
        applyOutputsLocked();
        Serial.println(run ? "PLC STATE: RUN" : "PLC STATE: STOP");
        success = true;
    }

    xSemaphoreGive(plcMutex);

    return success;
}

bool plcReadIo(uint32_t &inputs, uint32_t &outputs, bool &manual)
{
    if (!plcMutex || xSemaphoreTake(plcMutex, pdMS_TO_TICKS(10)) != pdTRUE)
        return false;
    inputs = effectiveInputsLocked();
    outputs = 0;
    manual = manualMode;
    outputs = actualOutputsLocked();
    xSemaphoreGive(plcMutex);
    return true;
}
bool plcReadSnapshot(uint8_t &state,
                     uint32_t &inputs,
                     uint32_t &outputs,
                     bool &manual)
{
    if (!plcMutex ||
        xSemaphoreTake(plcMutex, pdMS_TO_TICKS(10)) != pdTRUE)
        return false;

    state = plcGetStatus();
    inputs = effectiveInputsLocked();
    outputs = 0;
    manual = manualMode;

    outputs = actualOutputsLocked();

    xSemaphoreGive(plcMutex);
    return true;
}
// Read one action's diagnostic values without changing engine state.
void plcReadActionValues(uint8_t rule, uint8_t action, DeviceData::ActionValues &result)
{
    result = {};
    result.status = 1;
    if (!plcMutex || xSemaphoreTake(plcMutex, pdMS_TO_TICKS(10)) != pdTRUE) return;
    LynraActionType type;
    LynraValues values;
    if (nativeEngine && programLoaded && plcState != PlcState::Programming &&
        lynra_plc_get_action_info(nativeEngine, rule, action, &type, nullptr)) {
        result.type = static_cast<uint8_t>(type);
        result.status = 2;
        if (lynra_plc_get_values(nativeEngine, rule, action, &values) && values.count <= 22) {
            result.status = 0;
            result.count = static_cast<uint8_t>(values.count);
            for (size_t i = 0; i < values.count; ++i) {
                result.items[i].id = static_cast<uint8_t>(values.items[i].id);
                result.items[i].value = values.items[i].value;
            }
        }
    }
    xSemaphoreGive(plcMutex);
}

bool plcReadRules(uint8_t *counts, size_t capacity, size_t &count) {
    count = 0;
    if (!plcMutex || xSemaphoreTake(plcMutex, pdMS_TO_TICKS(10)) != pdTRUE) return false;
    bool ok = nativeEngine && plcState != PlcState::Programming;
    if (ok && programLoaded) {
        const size_t n = lynra_plc_get_rule_count(nativeEngine);
        ok = n <= capacity;
        for (size_t r = 0; ok && r < n; ++r) {
            size_t actions = 0;
            ok = lynra_plc_get_action_info(nativeEngine, r, 0, nullptr, &actions) && actions <= 255;
            if (ok) counts[r] = static_cast<uint8_t>(actions);
        }
        if (ok) count = n;
    }
    xSemaphoreGive(plcMutex);
    return ok;
}
bool plcReadProgramRevision(uint32_t &revision)
{
    if (!plcMutex ||
        xSemaphoreTake(plcMutex, pdMS_TO_TICKS(10)) != pdTRUE)
        return false;

    const bool ok =
        nativeEngine != nullptr &&
        plcState != PlcState::Programming;

    if (ok)
        revision = programRevision;

    xSemaphoreGive(plcMutex);

    return ok;
}