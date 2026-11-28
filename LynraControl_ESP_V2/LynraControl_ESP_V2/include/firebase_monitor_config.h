#pragma once

#include <stdint.h>

void FirebaseMonitorConfig_Poll();
void FirebaseMonitorConfig_Reset();

bool FirebaseMonitorConfig_IsHealthy();
bool FirebaseMonitorConfig_IsEnabled();

uint32_t FirebaseMonitorConfig_PublishInterval();