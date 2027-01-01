#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
using String=std::string;
using SemaphoreHandle_t=void*;
using TickType_t=uint32_t;
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
#define portMAX_DELAY UINT32_MAX
inline void* xSemaphoreCreateMutex(){return reinterpret_cast<void*>(1);}
inline int xSemaphoreTake(void*,uint32_t){return 1;}
inline void xSemaphoreGive(void*){}
extern uint32_t hostMs;
inline uint32_t millis(){return hostMs;}
struct HostSerial {void println(const char*){} template<class... T> void printf(const char*,T...){}};
extern HostSerial Serial;
struct HostEsp {unsigned getFreeHeap(){return 100000;} unsigned getMaxAllocHeap(){return 100000;}};
extern HostEsp ESP;
