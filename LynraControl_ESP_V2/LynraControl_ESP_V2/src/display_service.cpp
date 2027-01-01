#include "display_service.h"
#include "display_config.h"
#include "board_pins.h"
#include "lynra_display.h"
#include "device_api.h"
#include "plc_manager.h"
#include "ble_interface.h"
#include "wifi_interface.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "rtc_service.h"
#include <stdio.h>
#include <string.h>
#include "lynra_PLC_engine.h"

namespace {
constexpr char tag[] = "LYNRA_TFT";
constexpr int spiFrequencyHz = 10000000;
constexpr unsigned refreshMs = 200;
using DisplayConfig::Config;
using DisplayConfig::Field;
using DisplayConfig::Format;
using DisplayConfig::Policy;

lynra_screen_t selectPage(const Config &c, bool customReady, uint64_t elapsedMs) {
    if (!customReady || c.policy == Policy::Standard) return LYNRA_SCREEN_STANDARD;
    if (c.policy == Policy::Custom) return LYNRA_SCREEN_CUSTOM;
    const uint64_t standardMs = uint64_t(c.standardSeconds) * 1000;
    const uint64_t cycleMs = standardMs + uint64_t(c.customSeconds) * 1000;
    return (elapsedMs % cycleMs < standardMs) ? LYNRA_SCREEN_STANDARD : LYNRA_SCREEN_CUSTOM;
}

bool configureCustom(const Config &c) {
    if (c.policy == Policy::Standard) return false;
    esp_err_t err = lynra_display_set_layout(static_cast<lynra_layout_t>(c.layout));
    for (uint8_t i = 0; err == ESP_OK && i < c.layout; ++i) {
        const auto &f = c.fields[i];
        lynra_field_config_t appearance{};
        memcpy(appearance.title, f.title, sizeof appearance.title);
        memcpy(appearance.unit, f.unit, sizeof appearance.unit);
        appearance.type = f.format == Format::Boolean ? LYNRA_VALUE_BOOL : LYNRA_VALUE_TEXT;
        appearance.decimals = f.decimals;
        appearance.font_size = f.fontSize;
        appearance.color = f.color;
        err = lynra_display_config_field(i, &appearance);
    }
    if (err != ESP_OK)
        ESP_LOGE(tag, "CUSTOM config failed, using STANDARD: %s", esp_err_to_name(err));
    return err == ESP_OK;
}

bool readBoundValue(const Field &f, int64_t &value) {
    DeviceApi::ActionValues data{};
    DeviceApi::readActionValues(f.rule - 1, f.action - 1, data);
    if (data.status != 0 || data.type != f.actionType ||
        data.count > sizeof(data.items) / sizeof(data.items[0])) return false;
    for (uint8_t i = 0; i < data.count; ++i) {
        if (data.items[i].id == f.fieldId) {
            value = data.items[i].value;
            return true;
        }
    }
    return false;
}

esp_err_t setBoundValue(uint8_t i, const Field &f, int64_t value) {
    if (f.format == Format::Boolean)
        return (value == 0 || value == 1)
            ? lynra_display_set_bool(i, value != 0) : lynra_display_clear_field_value(i);
    char buf[LYNRA_TEXT_CAP];
    int n;
    if (f.format == Format::Integer) {
        // Do not narrow the engine's signed 64-bit diagnostics.
        n = snprintf(buf, sizeof buf, "%lld", static_cast<long long>(value));
    } else {
        if (value < 0) return lynra_display_clear_field_value(i);
        unsigned long long divisor;
        switch (f.format) {
        case Format::Seconds: divisor = 1000; break;
        case Format::Minutes: divisor = 60000; break;
        case Format::Hours: divisor = 3600000; break;
        default: return lynra_display_clear_field_value(i);
        }
        const auto ms = static_cast<unsigned long long>(value);
        // Validated decimals 0..6; integer math avoids long-timer float loss.
        const unsigned decimals = f.decimals % 7;
        if (!decimals) n = snprintf(buf, sizeof buf, "%llu", ms / divisor);
        else {
            unsigned long long scale = 1;
            for (unsigned d = 0; d < decimals; ++d) scale *= 10;
            const auto fraction = (ms % divisor) * scale / divisor;
            n = snprintf(buf, sizeof buf, "%llu.%0*llu",
                         ms / divisor, static_cast<int>(decimals), fraction);
        }
    }
    if (n < 0 || static_cast<size_t>(n) >= sizeof buf)
        return lynra_display_clear_field_value(i);
    return lynra_display_set_text(i, buf);
}

esp_err_t updateCustom(const Config &c, lynra_mode_t mode) {
    for (uint8_t i = 0; i < c.layout; ++i) {
        int64_t value = 0;
        const esp_err_t err = mode != LYNRA_PROGRAMMING && readBoundValue(c.fields[i], value)
            ? setBoundValue(i, c.fields[i], value)
            : lynra_display_clear_field_value(i);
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

bool readDisplayState(lynra_display_state_t &state, uint64_t &uptimeMs, bool &programTest) {
    DeviceApi::LiveSnapshot snapshot{};
    if (!DeviceApi::readLiveSnapshot(snapshot)) return false;
    // PROGRAMMING takes precedence; otherwise show manual mode if active.
    if (snapshot.state == 1) state.mode = LYNRA_PROGRAMMING;
    else if (snapshot.state == 3) state.mode = LYNRA_TEST;
    else if (snapshot.manual) state.mode = LYNRA_MANUAL;
    else if (snapshot.state == 2) state.mode = LYNRA_RUN;
    else if (snapshot.state == 0) state.mode = LYNRA_STOP;
    else return false;

    uptimeMs = snapshot.uptimeMs;
    state.inputs = static_cast<uint8_t>(snapshot.inputs & 0x0fU);
    state.outputs = static_cast<uint8_t>(snapshot.outputs & 0x0fU);
    programTest = false;
    if (state.mode == LYNRA_TEST) {
        PlcTestSnapshot test{};
        // TFT is a passive observer: never refresh the BLE session lease.
        if (!plcTestRead(test, false) || test.mode == PlcTestMode::None)
            return false; // session ended between reads; retry next frame
        if (test.mode == PlcTestMode::Program) {
            programTest = true;
            // Only display the engine's effective I and logical Q. The
            // physical output driver remains inhibited by plc_manager.
            state.inputs = static_cast<uint8_t>(test.effectiveInputs & 0x0fU);
            state.outputs = static_cast<uint8_t>(test.programOutputs & 0x0fU);
        } else {
            state.inputs = static_cast<uint8_t>(test.physicalInputs & 0x0fU);
            state.outputs = static_cast<uint8_t>(test.physicalOutputs & 0x0fU);
        }
    }
    state.wifi = wifiConnected();
    state.ble = bleIsConnected();

    const auto clock = RtcService::snapshot();
    state.seconds_of_day = clock.now.valid
        ? clock.now.second_of_day
        : LYNRA_CLOCK_UNAVAILABLE;
    return true;
}

void displayTask(void *) {
    Config active{};
    DisplayConfig::defaults(active);
    uint32_t revision = 0;
    DisplayConfig::read(active, revision);
    const st7735_config_t config = {
        SPI2_HOST, // HSPI: SCK GPIO14, MOSI GPIO13
        static_cast<gpio_num_t>(BoardPins::tftSck),
        static_cast<gpio_num_t>(BoardPins::tftMosi),
        static_cast<gpio_num_t>(BoardPins::tftCs),
        static_cast<gpio_num_t>(BoardPins::tftDc),
        static_cast<gpio_num_t>(BoardPins::tftRst),
        spiFrequencyHz, active.rotation
    };
    const esp_err_t init = st7735_init(&config);
    if (init != ESP_OK) {
        ESP_LOGE(tag, "SPI/display init failed: %s", esp_err_to_name(init));
        vTaskDelete(nullptr);
        return;
    }
    ESP_LOGI(tag, "READY: SPI %d Hz, rotation %u", spiFrequencyHz,
             static_cast<unsigned>(active.rotation));

    bool customReady = configureCustom(active);
    bool haveEpoch = false;
    uint64_t epochMs = 0;
    bool loggedError = false;
    for (;;) {
        Config incoming{};
        uint32_t nextRevision = 0;
        if (DisplayConfig::read(incoming, nextRevision) && nextRevision != revision) {
            const esp_err_t rotate = (active.rotation == incoming.rotation)
                ? ESP_OK : lynra_display_set_rotation(incoming.rotation);
            if (rotate == ESP_OK) {
                active = incoming;
                revision = nextRevision;
                customReady = configureCustom(active);
                haveEpoch = false; // new config starts its page cycle afresh
                ESP_LOGI(tag, "CONFIG APPLIED: rev=%lu mode=%u standard=%u custom=%u",
                         static_cast<unsigned long>(revision), static_cast<unsigned>(active.policy),
                         static_cast<unsigned>(active.standardSeconds), static_cast<unsigned>(active.customSeconds));
            } else if (!loggedError) {
                ESP_LOGE(tag, "Rotation failed: %s", esp_err_to_name(rotate));
                loggedError = true;
            }
        }
        lynra_display_state_t state{};
        uint64_t uptimeMs = 0;
        bool programTest = false;
        // The API releases its PLC mutex before any SPI calls.
        // If busy, hold the last frame; schedule uses real monotonic time.
        if (readDisplayState(state, uptimeMs, programTest)) {
            if (!haveEpoch || uptimeMs < epochMs) {
                epochMs = uptimeMs;
                haveEpoch = true;
            }
            // Always show I/Q and TEST during program testing, even if the
            // saved screen policy is CUSTOM. Normal policy resumes on exit.
            const lynra_screen_t page = programTest ? LYNRA_SCREEN_STANDARD
                : selectPage(active, customReady, uptimeMs - epochMs);
            // Read action data only when CUSTOM is about to be drawn.
            esp_err_t err = page == LYNRA_SCREEN_CUSTOM ? updateCustom(active, state.mode) : ESP_OK;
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
    const auto loaded = DisplayConfig::init();
    if (loaded == DisplayConfig::LoadResult::Loaded) {
        ESP_LOGI(tag, "DISPLAY NVS: LOADED");
    } else if (loaded == DisplayConfig::LoadResult::Missing) {
        ESP_LOGI(tag, "DISPLAY NVS: NO RECORD");
    } else {
        ESP_LOGE(tag, "DISPLAY NVS: %s, using defaults",
                 loaded == DisplayConfig::LoadResult::Invalid ? "INVALID RECORD" : "STORAGE ERROR");
    }
    Config boot{};
    uint32_t rev = 0;
    if (!DisplayConfig::read(boot, rev)) return false;
    ESP_LOGI(tag, "DISPLAY SETTINGS: mode=%u standard=%u custom=%u rotation=%u layout=%u",
             static_cast<unsigned>(boot.policy), static_cast<unsigned>(boot.standardSeconds),
             static_cast<unsigned>(boot.customSeconds), static_cast<unsigned>(boot.rotation),
             static_cast<unsigned>(boot.layout));
    return xTaskCreate(displayTask, "lynra_tft", 6144, nullptr,
                       tskIDLE_PRIORITY + 1, nullptr) == pdPASS;
}
