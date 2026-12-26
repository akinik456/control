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
#include <stdio.h>
#include "lynra_PLC_engine.h"

namespace {
constexpr char tag[] = "LYNRA_TFT";
constexpr uint8_t rotation = 0; // 0,1,2,3 = successive 90-degree turns.
constexpr int spiFrequencyHz = 10000000;
constexpr unsigned refreshMs = 200;

// First page-policy test. Next step will load these settings from NVS.
enum class ScreenPolicy : uint8_t { Standard, Custom, Mix };
constexpr ScreenPolicy screenPolicy = ScreenPolicy::Custom;
constexpr uint32_t standardSeconds = 3;
constexpr uint32_t customSeconds = 4;
constexpr lynra_layout_t customLayout = LYNRA_LAYOUT_3;
static_assert(rotation < 4, "Invalid TFT rotation");
static_assert(standardSeconds > 0 && customSeconds > 0, "MIX duration must be positive");

lynra_screen_t selectPage(ScreenPolicy policy, bool customReady, uint64_t elapsedMs) {
    if (!customReady || policy == ScreenPolicy::Standard) return LYNRA_SCREEN_STANDARD;
    if (policy == ScreenPolicy::Custom) return LYNRA_SCREEN_CUSTOM;
    constexpr uint64_t standardMs = uint64_t(standardSeconds) * 1000;
    constexpr uint64_t cycleMs = standardMs + uint64_t(customSeconds) * 1000;
    return (elapsedMs % cycleMs < standardMs) ? LYNRA_SCREEN_STANDARD : LYNRA_SCREEN_CUSTOM;
}

enum class ValueFormat : uint8_t { SignedCount, Seconds1, Hours3 };
struct Binding {
    uint8_t rule; // One-based rule number, as in mobile/serial menus.
    uint8_t action; // One-based function number.
    LynraActionType expectedType;
    LynraFieldId field;
    ValueFormat format;
    lynra_field_config_t appearance;
};

constexpr Binding bindings[] = {
    {1, 1, LYNRA_COUNTER_UP_DOWN, LYNRA_FIELD_COUNTER_VALUE, ValueFormat::SignedCount,
     {"ÜRETİM", "ADET", LYNRA_VALUE_INT32, 0, 3, 0x07E0}},
    {2, 1, LYNRA_TIMER_STOPWATCH, LYNRA_FIELD_ELAPSED_MS, ValueFormat::Seconds1,
     {"SÜRE", "SN", LYNRA_VALUE_TEXT, 0, 2, 0x07FF}},
    {3, 1, LYNRA_COUNTER_HOURS, LYNRA_FIELD_HOURS_TOTAL_MS, ValueFormat::Hours3,
     {"ÇALIŞMA", "SAAT", LYNRA_VALUE_TEXT, 0, 2, 0xFFE0}}
};
constexpr size_t bindingCount = sizeof(bindings) / sizeof(bindings[0]);
static_assert(bindingCount == static_cast<size_t>(customLayout), "CUSTOM layout mismatch");
static_assert(bindingCount <= LYNRA_FIELD_COUNT, "CUSTOM field count");

esp_err_t configureCustom() {
    esp_err_t err = lynra_display_set_layout(customLayout);
    if (err != ESP_OK) return err;
    for (size_t i = 0; i < bindingCount; ++i) {
        err = lynra_display_config_field(static_cast<uint8_t>(i), &bindings[i].appearance);
        if (err != ESP_OK) return err;
    }
    return ESP_OK;
}

bool readBoundValue(const Binding &b, int64_t &value) {
    if (!b.rule || !b.action) return false;
    DeviceApi::ActionValues data{};
    DeviceApi::readActionValues(b.rule - 1, b.action - 1, data);
    // Reject missing programs, unavailable fields and wrong function types.
    if (data.status != 0 || data.type != static_cast<uint8_t>(b.expectedType) ||
        data.count > sizeof(data.items) / sizeof(data.items[0])) return false;
    for (uint8_t i = 0; i < data.count; ++i) {
        if (data.items[i].id == static_cast<uint8_t>(b.field)) {
            value = data.items[i].value;
            return true;
        }
    }
    return false;
}

esp_err_t setBoundValue(uint8_t i, ValueFormat format, int64_t value) {
    if (format == ValueFormat::SignedCount) {
        if (value < INT32_MIN || value > INT32_MAX)
            return lynra_display_clear_field_value(i);
        return lynra_display_set_int32(i, static_cast<int32_t>(value));
    }
    if (value < 0) return lynra_display_clear_field_value(i);
    // Exact integer conversion (truncate, not round). No float precision loss
    // when displaying a long-running 64-bit millisecond counter.
    const auto ms = static_cast<unsigned long long>(value);
    char buf[LYNRA_TEXT_CAP];
    int n;
    if (format == ValueFormat::Seconds1) {
        n = snprintf(buf, sizeof buf, "%llu.%01llu", ms / 1000, (ms % 1000) / 100);
    } else {
        n = snprintf(buf, sizeof buf, "%llu.%03llu", ms / 3600000, (ms % 3600000) / 3600);
    }
    if (n < 0 || static_cast<size_t>(n) >= sizeof buf)
        return lynra_display_clear_field_value(i);
    return lynra_display_set_text(i, buf);
}

esp_err_t updateCustom(lynra_mode_t mode) {
    for (size_t i = 0; i < bindingCount; ++i) {
        const uint8_t index = static_cast<uint8_t>(i);
        int64_t value = 0;
        // Avoid reading a program while it is being replaced. A missing/no
        // longer matching action must show --, not an old or invented count.
        const esp_err_t err = mode != LYNRA_PROGRAMMING && readBoundValue(bindings[i], value)
            ? setBoundValue(index, bindings[i].format, value)
            : lynra_display_clear_field_value(index);
        if (err != ESP_OK) return err;
    }
    return ESP_OK;
}

bool wifiConnected() {
    const auto state = wifiInterfaceGetState();
    return state == WifiState::Connected ||
           state == WifiState::FirebaseReady ||
           state == WifiState::CloudOnline;
}

bool readDisplayState(lynra_display_state_t &state, uint64_t &uptimeMs) {
    DeviceApi::LiveSnapshot snapshot{};
    if (!DeviceApi::readLiveSnapshot(snapshot)) return false;
    // PROGRAMMING takes precedence; otherwise show manual mode if active.
    if (snapshot.state == 1) state.mode = LYNRA_PROGRAMMING;
    else if (snapshot.manual) state.mode = LYNRA_MANUAL;
    else if (snapshot.state == 2) state.mode = LYNRA_RUN;
    else if (snapshot.state == 0) state.mode = LYNRA_STOP;
    else return false;

    uptimeMs = snapshot.uptimeMs;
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

    // Configuration only; no SPI drawing until the first valid snapshot.
    bool customReady = false;
    if (screenPolicy != ScreenPolicy::Standard) {
        const esp_err_t err = configureCustom();
        customReady = err == ESP_OK;
        if (!customReady)
            ESP_LOGE(tag, "CUSTOM config failed, using STANDARD: %s", esp_err_to_name(err));
    }

    bool haveEpoch = false;
    uint64_t epochMs = 0;
    bool loggedError = false;
    for (;;) {
        lynra_display_state_t state{};
        uint64_t uptimeMs = 0;
        // The API releases its PLC mutex before any SPI calls.
        // If busy, hold the last frame; schedule uses real monotonic time.
        if (readDisplayState(state, uptimeMs)) {
            if (!haveEpoch || uptimeMs < epochMs) {
                epochMs = uptimeMs;
                haveEpoch = true;
            }
            const lynra_screen_t page = selectPage(screenPolicy, customReady, uptimeMs - epochMs);
            // Read action data only when CUSTOM is about to be drawn.
            esp_err_t err = page == LYNRA_SCREEN_CUSTOM ? updateCustom(state.mode) : ESP_OK;
            if (err == ESP_OK) err = lynra_display_update_page(page, &state);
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
