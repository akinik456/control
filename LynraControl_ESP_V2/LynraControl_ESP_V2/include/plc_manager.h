#pragma once
#include "device_data.h"
#include "commissioning_test.h"
#include "device_config.h"
#include <Arduino.h>
#include "models/control_program.h"

bool plcInit();
void plcLoop();

bool plcRun();
void plcStop();

uint8_t plcGetStatus();

bool plcLoadProgram(const ControlProgram &program);
bool plcPreflightProgram(const ControlProgram &program);

bool plcBeginProgramming(bool runAfter = true);
void plcAbortProgramming();
bool plcFinishProgramming(bool runAfter = true);
// Read effective inputs, actual outputs and manual mode.
bool plcReadIo(uint32_t &inputs, uint32_t &outputs, bool &manual);

bool plcSetManualMode(bool enabled, uint32_t inputMask = 0xFFFFFFFFUL, uint32_t outputMask = 0xFFFFFFFFUL);
bool plcApplyIoSettings(const DeviceConfig::IoSettings &settings);
bool plcSetManualOutput(uint8_t index, bool on);
bool plcSetModbusInput(uint8_t index, bool on);
bool plcSetModbusBatch(bool output, uint32_t mask, uint32_t values);
bool plcSetModbusOutput(uint8_t index, bool on);

bool plcSetManualInput(uint8_t index, bool on);

bool plcReadEvents(uint32_t cursor, DeviceData::IoEventBatch &batch);
void plcReadActionValues(uint8_t rule, uint8_t action, DeviceData::ActionValues &result);

bool plcReadRules(uint8_t *counts, size_t capacity, size_t &count);
bool plcReadSnapshot(uint8_t &state,
                     uint32_t &inputs,
                     uint32_t &outputs,
                     bool &manual);
										 
bool plcReadProgramRevision(uint32_t &revision);

// Internal function event stream; independent of the existing IO history.
#include "plc_native/lynra_PLC_engine.h"
struct PlcFunctionEvent {
    LynraEvent event;
    uint32_t programRevision;
};
struct PlcFunctionEventBatch {
    uint64_t first;
    uint64_t next;
    bool lost;
    uint8_t count;
    PlcFunctionEvent records[10];
};
// cursor=0 starts at the oldest retained record. Use batch.next thereafter.
bool plcReadFunctionEvents(uint64_t cursor, PlcFunctionEventBatch &batch, bool latestOnLoss = false);
// Disabled by default. Enabling starts a fresh capture; cursors remain monotonic.
bool plcSetFunctionEventCapture(bool enabled);

// System events share the function capture enable/disable lifecycle.
enum class PlcSystemEventType : uint8_t { Manual, State, ProgramRevision };
struct PlcSystemEvent {
    uint64_t ms;
    uint32_t value;
    PlcSystemEventType type;
};
struct PlcSystemEventBatch {
    uint64_t first, next;
    bool lost;
    uint8_t count;
    PlcSystemEvent records[10];
};
bool plcReadSystemEvents(uint64_t cursor, PlcSystemEventBatch &batch, bool latestOnLoss = false);

// Dedicated commissioning operations, independent of legacy manual controls.
bool plcTestBegin(PlcTestMode mode);
bool plcTestEnd();
bool plcTestActive();
bool plcTestRead(PlcTestSnapshot &snapshot, bool refresh);
bool plcTestSetInput(uint8_t index,uint8_t source);
bool plcTestSetOutput(uint8_t index,bool on);

// Raw test signal (uA/uV). Only commissioning Program mode with bench build.
bool plcTestSetAnalogRaw(bool valid, int32_t raw);

// Atomic A1 observation. Test-injected values are explicitly identified.
struct PlcAnalogSnapshot {
    bool configured, used, present, valid, test, benchEnabled, hardwareReady;
    uint8_t type, decimals;
    int32_t raw;
    int64_t scaled, minimum, maximum;
    char unit[49];
};
bool plcReadAnalogSnapshot(PlcAnalogSnapshot &snapshot);
