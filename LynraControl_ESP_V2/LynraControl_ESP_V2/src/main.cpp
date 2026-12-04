#include <esp_ota_ops.h>
#include <Arduino.h>
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <esp_heap_caps.h>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <stdlib.h>
#include "plc_manager.h"
#include "ble_interface.h"
#include "serial_interface.h"
#include "plc_program_store.h"
#include "models/control_program.h"
#include "wifi_interface.h"
#include "device_identity.h"
#include "device_license.h"
#include <Preferences.h>
#include "device_api.h"
#include "device_config.h"
#include "program_identity.h"

// 907069F8C1C4
//n0EwCOBq3qxRUke0hq8fiZ4vYc-E4-aGofN7Zl4p-V4eLHCD50c_nY-aSJ5DUBIKGRd30Top5s2FQ7JuHVy5Mw

bool plcRunAtBoot(); // Boot-only entry point in plc_manager.cpp

// Temporary heap buffer: avoid both static DRAM overflow and task stack overflow.
namespace
{

  void printHeapStats(const char *name, uint32_t caps)
  {
    multi_heap_info_t info = {};
    heap_caps_get_info(&info, caps);
    Serial.printf("[MEM] %s TOTAL=%u USED=%u FREE=%u MIN_FREE=%u LARGEST=%u bytes\n",
                  name, (unsigned)(info.total_allocated_bytes + info.total_free_bytes),
                  (unsigned)info.total_allocated_bytes, (unsigned)info.total_free_bytes,
                  (unsigned)info.minimum_free_bytes, (unsigned)info.largest_free_block);
  }

  void printTaskStackStats()
  {
#if defined(CONFIG_FREERTOS_USE_TRACE_FACILITY) && CONFIG_FREERTOS_USE_TRACE_FACILITY
    const UBaseType_t capacity = uxTaskGetNumberOfTasks() + 4;
    TaskStatus_t *tasks = static_cast<TaskStatus_t *>(calloc(capacity, sizeof(TaskStatus_t)));
    if (!tasks) { Serial.println("[STACK] SNAPSHOT ALLOC FAILED"); return; }
    const UBaseType_t count = uxTaskGetSystemState(tasks, capacity, nullptr);
    Serial.printf("[STACK] TASKS=%u (minimum unused stack, bytes)\n", (unsigned)count);
    for (UBaseType_t i = 0; i < count; ++i)
      Serial.printf("[STACK] %-16s FREE_MIN=%u PRIO=%u\n",
                    tasks[i].pcTaskName, (unsigned)tasks[i].usStackHighWaterMark,
                    (unsigned)tasks[i].uxCurrentPriority);
    free(tasks);
#else
    Serial.println("[STACK] TRACE FACILITY DISABLED");
#endif
  }

  size_t cachedSketchSize = 0;

  void printMemoryStats()
  {
    Serial.printf("\n[MEM] UPTIME=%lu ms\n", (unsigned long)millis());
    printHeapStats("INTERNAL", MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    printHeapStats("PSRAM", MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    Serial.printf("[MEM] FLASH CHIP=%u APP=%u bytes\n",
                  (unsigned)ESP.getFlashChipSize(), (unsigned)cachedSketchSize);
    const size_t total = LittleFS.totalBytes();
    if (total != 0)
      Serial.printf("[MEM] LITTLEFS TOTAL=%u USED=%u bytes\n",
                    (unsigned)total, (unsigned)LittleFS.usedBytes());
    else
      Serial.println("[MEM] LITTLEFS unavailable");
  }

  void restoreProgramFromFlash()
  {
    Serial.println("PLC RESTORE: START");
    if (!PlcProgramStore::begin())
    {
      Serial.println("PLC RESTORE: LITTLEFS MOUNT FAILED - NO FORMAT");
      return;
    }
    if (!PlcProgramStore::hasProgram())
    {
      Serial.println("PLC RESTORE: NO VALID FLASH RECORD");
      return;
    }

    uint8_t *savedProgram = static_cast<uint8_t *>(malloc(PlcProgramStore::kMaxProgramSize));
    if (!savedProgram)
    {
      Serial.println("PLC RESTORE: BUFFER ALLOCATION FAILED - STOP");
      return;
    }
    size_t length = 0;
    if (!PlcProgramStore::load(savedProgram, PlcProgramStore::kMaxProgramSize, length))
    {
      free(savedProgram);
      Serial.println("PLC RESTORE: FLASH READ/CRC FAILED");
      return;
    }

    char programId[ProgramIdentity::kIdSize] = {};

const bool identityOk = ProgramIdentity::calculate(
    savedProgram, length,
    programId, sizeof(programId));

JsonDocument doc;
const DeserializationError err = deserializeJson(doc, savedProgram, length);
free(savedProgram);
    if (err)
    {
      // The previously committed smoke-test payload is intentionally not JSON.
      Serial.println("PLC RESTORE: RECORD IS NOT PLC JSON - STOP");
      return;
    }

    ControlProgram program;
    if (!program.fromJson(doc.as<JsonVariantConst>()))
    {
      Serial.println("PLC RESTORE: PROGRAM PARSE FAILED - STOP");
      return;
    }
    String validationError;
    if (!program.validate(validationError))
    {
      Serial.printf("PLC RESTORE: VALIDATION FAILED: %s\n", validationError.c_str());
      return;
    }
    if (!plcLoadProgram(program))
    {
      Serial.println("PLC RESTORE: ENGINE LOAD FAILED - STOP");
      return;
    }
		
		if (identityOk && DeviceApi::setActiveProgramId(programId))
{
    Serial.printf("PROGRAM ID: %s\n", programId);
}
else
{
    Serial.println("PROGRAM ID: FAILED");
}
    if (plcRunAtBoot())
    {
      Serial.println("PLC RESTORE: PROGRAM LOADED - STATE RUN");
    }
    else
    {
      plcStop();
      Serial.println("PLC RESTORE: RUN FAILED - STATE STOP");
    }
  }
} // namespace

void setup()
{
  Serial.begin(115200);
  // Read image metadata before BLE and Wi-Fi workers start.
  cachedSketchSize = ESP.getSketchSize();
	
	
	
	if (!DeviceLicense_Init())
	{
			Serial.println("LICENSE INIT FAILED");
	}
	if (!DeviceIdentity_Init())
	{
			Serial.println("IDENTITY INIT FAILED");
	}
  const esp_partition_t *running = esp_ota_get_running_partition();
  const esp_partition_t *next = esp_ota_get_next_update_partition(NULL);

  Serial.printf("OTA RUNNING: %s\n", running->label);
  Serial.printf("OTA TARGET: %s\n", next->label);
  Serial.printf("OTA CAPACITY: %u bytes\n", (unsigned)next->size);

  esp_ota_img_states_t state;
  esp_err_t err = esp_ota_get_state_partition(running, &state);

  Serial.printf("OTA STATE RESULT: %s\n", esp_err_to_name(err));

  if (err == ESP_OK)
  {
    Serial.printf("OTA STATE: %d\n", (int)state);
  }

#ifdef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
  Serial.println("OTA ROLLBACK CONFIG: ENABLED");
#else
  Serial.println("OTA ROLLBACK CONFIG: DISABLED");
#endif
  if (!plcInit())
  {
    Serial.println("PLC INIT FAILED");
    while (true)
      delay(1000);
  }
	if (!DeviceAccess::init())
{
    Serial.println("DEVICE ACCESS INIT FAILED");

    while (true)
        delay(1000);
}
  if (!DeviceConfig::init()) Serial.println("DEVICE CONFIG INIT FAILED");
  serialInterfaceInit();
  restoreProgramFromFlash();
  if (!bleInit())
  {
    Serial.println("BLE INIT FAILED");
    while (true)
      delay(1000);
  }
  if (!wifiInterfaceInit())
  {
    Serial.println("WIFI TASK INIT FAILED");
  }
}

void loop()
{
  plcLoop();
  bleLoop();
  serialInterfaceLoop();
  static uint32_t lastMemoryReport = 0;
  const uint32_t now = millis();
  if (now - lastMemoryReport >= 5000)
  {
    lastMemoryReport = now;
    printMemoryStats();
    static uint32_t lastStackReport = 0;
    if (now - lastStackReport >= 30000)
    {
      lastStackReport = now;
      printTaskStackStats();
    }
  }
  delay(1);
}
