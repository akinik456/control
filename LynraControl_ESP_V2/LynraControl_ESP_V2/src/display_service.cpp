#include "display_service.h"
#include "board_pins.h"
#include "lynra_display.h"
#include "device_api.h"
#include "ble_interface.h"
#include "wifi_interface.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <time.h>

namespace {
constexpr char tag[] = "LYNRA_TFT";
constexpr uint8_t rotation = 0; // 0,1,2,3 = successive 90-degree turns.
constexpr int spiFrequencyHz = 10000000;
constexpr unsigned refreshMs = 200;

bool wifiConnected() {
    const auto state = wifiInterfaceGetState();
    return state == WifiState::Connected ||
           state == WifiState::FirebaseReady ||
           state == WifiState::CloudOnline;
}

bool readDisplayState(lynra_display_state_t &state) {
    DeviceApi::LiveSnapshot snapshot{};
    if (!DeviceApi::readLiveSnapshot(snapshot)) return false;
    // PROGRAMMING takes precedence; otherwise show manual mode if active.
    if (snapshot.state == 1) state.mode = LYNRA_PROGRAMMING;
    else if (snapshot.manual) state.mode = LYNRA_MANUAL;
    else if (snapshot.state == 2) state.mode = LYNRA_RUN;
    else if (snapshot.state == 0) state.mode = LYNRA_STOP;
    else return false;

    state.inputs = static_cast<uint8_t>(snapshot.inputs & 0x0fU);
    state.outputs = static_cast<uint8_t>(snapshot.outputs & 0x0fU);
    state.wifi = wifiConnected();
    state.ble = bleIsConnected();

    // Same validity threshold as FirebaseTls_Prepare. No new SNTP client.
    // System time is UTC; a future RTC/time-zone policy belongs to control.
    const time_t now = time(nullptr);
    state.seconds_of_day = now >= 1767225600LL
        ? static_cast<uint32_t>(now % 86400)
        : LYNRA_CLOCK_UNAVAILABLE;
    return true;
}

void displayTask(void *) {
    const st7735_config_t config = {
        SPI3_HOST,
        static_cast<gpio_num_t>(BoardPins::tftSck),
        static_cast<gpio_num_t>(BoardPins::tftMosi),
        static_cast<gpio_num_t>(BoardPins::tftCs),
        static_cast<gpio_num_t>(BoardPins::tftDc),
        static_cast<gpio_num_t>(BoardPins::tftRst),
        spiFrequencyHz, rotation
    };
    const esp_err_t init = st7735_init(&config);
    if (init != ESP_OK) {
        ESP_LOGE(tag, "SPI/display init failed: %s", esp_err_to_name(init));
        vTaskDelete(nullptr);
        return;
    }
    ESP_LOGI(tag, "READY: SPI %d Hz, rotation %u", spiFrequencyHz,
             static_cast<unsigned>(rotation));

    bool loggedError = false;
    for (;;) {
        lynra_display_state_t state{};
        // The API releases its PLC mutex before any of the SPI calls below.
        // On a busy snapshot, keep the last valid frame and retry next tick.
        if (readDisplayState(state)) {
            const esp_err_t err = lynra_display_update(&state);
            if (err != ESP_OK) {
                if (!loggedError) ESP_LOGE(tag, "Render failed: %s", esp_err_to_name(err));
                loggedError = true;
            } else {
                loggedError = false;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(refreshMs) + 1);
    }
}
}

bool displayServiceStart() {
    return xTaskCreate(displayTask, "lynra_tft", 6144, nullptr,
                       tskIDLE_PRIORITY + 1, nullptr) == pdPASS;
}
