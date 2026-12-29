#pragma once

#include <stdint.h>
#include "sdkconfig.h"

// ESP32-WROOM-32E final PCB: ESP32-32E(7).xlsx.
// ESP32-WROOM-32D DevKit uses the same GPIO assignments.
// ESP32-S3 retains the previous profile and serial routing.
namespace BoardPins {
#if defined(CONFIG_IDF_TARGET_ESP32)
constexpr uint8_t inputs[] = {36, 39, 34, 35};
constexpr uint8_t outputs[] = {16, 17, 18, 19};
constexpr int rs232Uart = 2, rs232Rx = 32, rs232Tx = 33;
constexpr int rs485Uart = 1, rs485Rx = 27, rs485Tx = 25, rs485De = 26;
constexpr int tftSck = 14, tftMosi = 13, tftDc = 23, tftCs = 4, tftRst = 15;
constexpr int rtcSda = 21, rtcScl = 22;
// No buttons. GPIO5, GPIO12 and GPIO23 are unassigned.
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
constexpr uint8_t inputs[] = {4, 5, 6, 7};
constexpr uint8_t outputs[] = {8, 9, 10, 11};
constexpr int rs232Uart = 2, rs232Rx = 17, rs232Tx = 18;
constexpr int rs485Uart = 1, rs485Rx = 13, rs485Tx = 14, rs485De = 12;
#else
#error Unsupported hardware target
#endif
}
