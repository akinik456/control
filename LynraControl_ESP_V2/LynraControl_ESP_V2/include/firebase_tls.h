#pragma once
#include <WiFiClientSecure.h>
// Returns false until network time is available. Never falls back to insecure TLS.
bool FirebaseTls_Prepare(WiFiClientSecure& client);
