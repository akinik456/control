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
