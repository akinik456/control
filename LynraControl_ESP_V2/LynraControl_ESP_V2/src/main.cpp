#include <esp_ota_ops.h>
#include <Arduino.h>
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <stdlib.h>
#include "plc_manager.h"
#include "ble_interface.h"
#include "serial_interface.h"
#include "modbus_slave.h"
#include "plc_program_store.h"
#include "models/control_program.h"
#include "wifi_interface.h"
#include "device_identity.h"
#include "device_license.h"
#include <Preferences.h>
#include "device_api.h"
#include "device_config.h"
#include "program_identity.h"
#include "rtc_service.h"
#if defined(CONFIG_IDF_TARGET_ESP32)
#include "display_service.h"
#endif

// 907069F8C1C4
//n0EwCOBq3qxRUke0hq8fiZ4vYc-E4-aGofN7Zl4p-V4eLHCD50c_nY-aSJ5DUBIKGRd30Top5s2FQ7JuHVy5Mw

bool plcRunAtBoot(); // Boot-only entry point in plc_manager.cpp

namespace
{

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
	
	
	
	if (!DeviceLicense_Init())
	{
			Serial.println("LICENSE INIT FAILED");
	}
	if (!DeviceIdentity_Init())
	{
			Serial.println("IDENTITY INIT FAILED");
	}
  DeviceConfig::configureHardware();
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
  if (!DeviceConfig::hardwareReady()) {
    Serial.println("PRODUCTION MODE: hardware disabled");
    if (!bleInit()) while (true) delay(1000);
    return;
  }
  if (!DeviceConfig::init()) Serial.println("DEVICE CONFIG INIT FAILED");
  DeviceConfig::IoSettings ioSettings{};
  if (!DeviceConfig::readIoSettings(ioSettings) || !plcApplyIoSettings(ioSettings)) {
    Serial.println("IO SETTINGS INIT FAILED");
    while (true) delay(1000);
  }
  if (!RtcService::init()) Serial.println("RTC INIT FAILED - time conditions unavailable");
  serialInterfaceInit();
  restoreProgramFromFlash();
  if (!modbusSlaveInit()) Serial.println("MODBUS INIT FAILED");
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
#if defined(CONFIG_IDF_TARGET_ESP32)
  if (!displayServiceStart()) Serial.println("TFT TASK INIT FAILED");
#endif
}

void loop()
{
  DeviceApi::serviceManualTimeout();
  if (DeviceConfig::hardwareReady()) RtcService::poll();
  plcLoop();
  bleLoop();
  if (DeviceConfig::hardwareReady()) serialInterfaceLoop();
  delay(1);
}
