#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <cstring>
class String {
 std::string s;
public:
 String()=default;
 String(const char *p):s(p?p:""){}
 String(const std::string &p):s(p){}
 bool isEmpty()const{return s.empty();}
 const char *c_str()const{return s.c_str();}
 bool operator==(const String&o)const{return s==o.s;}
 bool operator!=(const String&o)const{return !(*this==o);}
 friend String operator+(const char *p,const String&o){return String(std::string(p)+o.s);}
};
struct FakeSerial {
 template<class... T> void printf(const char*,T...) {}
 void println(const char*) {}
};
extern FakeSerial Serial;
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
struct HostEsp {unsigned getFreeHeap(){return 100000;} unsigned getMaxAllocHeap(){return 100000;}};
extern HostEsp ESP;
