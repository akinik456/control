#include <Arduino.h>
#include <WiFi.h>
#include "wifi_interface.h"
#include "wifi_config_store.h"
#include "firebase_session.h"
#include "firebase_live_publisher.h"
#include "device_license.h"
#include <atomic>
#include <string.h>
#include "firebase_device_registry.h"
#include "firebase_monitor_config.h"
#include "firebase_action_publisher.h"
#include "firebase_program_publisher.h"
#include "firebase_command_handler.h"
namespace
{
std::atomic<bool> pauseRequested{false};
std::atomic<bool> pauseReady{false};
std::atomic<bool> wifiTaskStarted{false};
std::atomic<bool> wifiConfigChanged{false};
std::atomic<WifiState> wifiState{WifiState::Disabled};
    void wifiTask(void *parameter)
    {
 
WifiConfig config{};

if (!WifiConfig_Load(config))
{
    Serial.println("[WIFI] NOT CONFIGURED");
		wifiState = WifiState::NotConfigured;
    wifiTaskStarted = false;
    vTaskDelete(nullptr);
    return;
}

WiFi.mode(WIFI_STA);
WiFi.setAutoReconnect(true);
WiFi.begin(config.ssid, config.password);

        bool wasConnected = false;
        uint32_t lastRetry = millis();

        Serial.println("[WIFI] Connecting...");

        for (;;)
        {
					if (pauseRequested.load()) {
        if (!pauseReady.load()) {
            FirebaseCommandHandler_Stop();
            if (!FirebaseCommandHandler_IsStopped()) {
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            WiFi.setAutoReconnect(false);
            if (WiFi.mode(WIFI_OFF)) {
                wifiState = WifiState::Connecting;
                FirebaseLivePublisher_ResetStatus();
                FirebaseMonitorConfig_Reset();
                Serial.printf("[WIFI] TRANSFER OFF heap=%u largest=%u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
                pauseReady = true;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(20));
        continue;
    }
    if (pauseReady.exchange(false)) {
        WiFi.mode(WIFI_STA);
        WiFi.setAutoReconnect(true);
        WiFi.begin(config.ssid, config.password);
        wasConnected = false;
        lastRetry = millis();
        Serial.println("[WIFI] TRANSFER RESUME");
    }
    if (wifiConfigChanged.exchange(false))
{
    WifiConfig newConfig{};

    if (WifiConfig_Load(newConfig))
    {
        if (strcmp(config.ssid, newConfig.ssid) != 0 ||
            strcmp(config.password, newConfig.password) != 0)
        {
            FirebaseCommandHandler_Stop();
            if (!FirebaseCommandHandler_IsStopped()) {
                wifiConfigChanged = true;
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            Serial.println("[WIFI] CONFIG CHANGED");
wifiState = WifiState::Connecting;
FirebaseLivePublisher_ResetStatus();
FirebaseMonitorConfig_Reset();
            WiFi.setAutoReconnect(false);
            WiFi.disconnect(false, false);

            vTaskDelay(pdMS_TO_TICKS(250));

            config = newConfig;

            wasConnected = false;
            lastRetry = millis();

            WiFi.setAutoReconnect(true);
            WiFi.begin(config.ssid, config.password);

            Serial.println("[WIFI] Connecting...");

            vTaskDelay(pdMS_TO_TICKS(250));
            continue;
        }
    }
    else
    {
        Serial.println("[WIFI] CONFIG RELOAD FAILED");
        wifiConfigChanged = true;
    }
}
            const bool connected =
                WiFi.status() == WL_CONNECTED;

            if (connected != wasConnected)
            {
                wasConnected = connected;

                if (connected)
                {
                    Serial.println("[WIFI] Connected");
                    Serial.print("[WIFI] IP: ");
                    Serial.println(WiFi.localIP());

                    Serial.printf(
                        "[WIFI] Heap: %u, Largest: %u\n",
                        ESP.getFreeHeap(),
                        ESP.getMaxAllocHeap());
                }
                else
                {
                    Serial.println("[WIFI] Disconnected");
                }
            }

            if (!connected &&
                millis() - lastRetry >= 10000UL)
            {

                lastRetry = millis();

                Serial.println("[WIFI] Reconnecting...");
                WiFi.reconnect();
            }
						if (connected)
{
    if (FirebaseMonitorConfig_IsHealthy() &&
    (!FirebaseMonitorConfig_IsEnabled() ||
     FirebaseLivePublisher_IsHealthy()))
        wifiState = WifiState::CloudOnline;
    else if (!FirebaseSession_IdToken().isEmpty())
        wifiState = WifiState::FirebaseReady;
    else
        wifiState = WifiState::Connected;

    if (!pauseRequested.load()) FirebaseSession_Poll();
    if (!pauseRequested.load()) FirebaseCommandHandler_PublishAck(FirebaseSession_IdToken(), FirebaseMonitorConfig_IsHealthy() && FirebaseMonitorConfig_IsEnabled());
		if (!pauseRequested.load()) FirebaseDeviceRegistry_Poll();
		if (!pauseRequested.load()) FirebaseMonitorConfig_Poll();
		if (!pauseRequested.load()) FirebaseLivePublisher_Poll();
		if (!pauseRequested.load()) FirebaseActionPublisher_Poll();
		if (!pauseRequested.load()) FirebaseProgramPublisher_Poll();
    FirebaseCommandHandler_Poll(FirebaseSession_IdToken(), !pauseRequested.load() && FirebaseMonitorConfig_IsHealthy() && FirebaseMonitorConfig_IsEnabled());

    if (WiFi.status() != WL_CONNECTED)
    {
        FirebaseCommandHandler_Stop();
        FirebaseLivePublisher_ResetStatus();
				FirebaseMonitorConfig_Reset();
        wifiState = WifiState::Connecting;
    }
    else if (FirebaseMonitorConfig_IsHealthy() &&
    (!FirebaseMonitorConfig_IsEnabled() ||
     FirebaseLivePublisher_IsHealthy()))
        wifiState = WifiState::CloudOnline;
    else if (!FirebaseSession_IdToken().isEmpty())
        wifiState = WifiState::FirebaseReady;
    else
        wifiState = WifiState::Connected;
}
else
{
    FirebaseCommandHandler_Stop();
    FirebaseLivePublisher_ResetStatus();
		FirebaseMonitorConfig_Reset();
    wifiState = WifiState::Connecting;
}

            vTaskDelay(pdMS_TO_TICKS(250));
						
        }
    }

}

bool wifiInterfaceInit()
{
    if (!DeviceLicense_IsWifiEnabled())
    {
        Serial.println("[WIFI] DISABLED BY LICENSE");
				wifiState = WifiState::Disabled;
        return true;
    }

    if (wifiTaskStarted.load())
        return true;

    WifiConfig config{};

    if (!WifiConfig_Load(config))
    {
        Serial.println("[WIFI] NOT CONFIGURED");
				wifiState = WifiState::NotConfigured;
        return true;
    }

    bool expected = false;

    if (!wifiTaskStarted.compare_exchange_strong(
        expected, true))
{
    return true;
}

wifiState = WifiState::Connecting;

    if (xTaskCreate(
            wifiTask,
            "wifiTask",
            12288,
            nullptr,
            1,
            nullptr) != pdPASS)
    {
        wifiTaskStarted = false;
				wifiState = WifiState::TaskError;
        return false;
    }

    return true;
}
void wifiInterfaceConfigChanged()
{
    wifiConfigChanged = true;
}
WifiState wifiInterfaceGetState()
{
    return wifiState.load();
}
void wifiInterfaceRequestPause() { pauseRequested = true; }
bool wifiInterfacePauseReady() { return !wifiTaskStarted.load() || pauseReady.load(); }
void wifiInterfaceResume() { pauseRequested = false; }
