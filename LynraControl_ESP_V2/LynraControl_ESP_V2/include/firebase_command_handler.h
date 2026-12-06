#pragma once
#include <Arduino.h>
// Called only from wifiTask. Worker owns its private token copy.
void FirebaseCommandHandler_Poll(const String& token, bool enabled);
void FirebaseCommandHandler_Stop();
bool FirebaseCommandHandler_IsStopped();

void FirebaseCommandHandler_PublishAck(const String& token, bool enabled);
