// Host-only typed DOM test double; not the real ArduinoJson implementation.
#pragma once
#include "Arduino.h"
#include <map>
#include <vector>
#include <memory>
#include <type_traits>
#include <limits>
class JsonVariantConst;
class JsonArrayConst;
class JsonObjectConst;
struct Node {
 enum Kind {Null,Int,Bool,Text,Array,Object} kind=Null;
 int64_t n=0;
 std::string text;
 std::vector<JsonVariantConst> array;
 std::map<std::string,JsonVariantConst> object;
};
class JsonVariantConst {
 std::shared_ptr<Node> p;
public:
 JsonVariantConst():p(std::make_shared<Node>()){}
 JsonVariantConst(int64_t n):JsonVariantConst(){p->kind=Node::Int;p->n=n;}
 JsonVariantConst(int n):JsonVariantConst(int64_t(n)){}
 JsonVariantConst(bool n):JsonVariantConst(){p->kind=Node::Bool;p->n=n;}
 JsonVariantConst(const char*s):JsonVariantConst(){p->kind=Node::Text;p->text=s;}
 JsonVariantConst(std::vector<JsonVariantConst> v):JsonVariantConst(){p->kind=Node::Array;p->array=v;}
 JsonVariantConst(std::map<std::string,JsonVariantConst> v):JsonVariantConst(){p->kind=Node::Object;p->object=v;}
 bool isNull()const{return p->kind==Node::Null;}
 JsonVariantConst operator[](const char*k)const{auto i=p->object.find(k);return i==p->object.end()?JsonVariantConst():i->second;}
 template<class T> bool is()const;
 template<class T> T as()const;
 template<class T> T operator|(T fallback)const{return is<T>()?as<T>():fallback;}
 const std::vector<JsonVariantConst>& array()const{return p->array;}
};
class JsonObjectConst:public JsonVariantConst {
public: JsonObjectConst(JsonVariantConst j):JsonVariantConst(j){}
};
class JsonArrayConst:public JsonVariantConst {
public: JsonArrayConst(JsonVariantConst j):JsonVariantConst(j){}
 bool isNull()const;
 size_t size()const{return array().size();}
 std::vector<JsonVariantConst>::const_iterator begin()const{return array().begin();}
 std::vector<JsonVariantConst>::const_iterator end()const{return array().end();}
};
template<class T> bool JsonVariantConst::is()const{
 return p->kind==Node::Int && p->n>=std::numeric_limits<T>::min() && p->n<=std::numeric_limits<T>::max();
}
template<> inline bool JsonVariantConst::is<bool>()const{return p->kind==Node::Bool;}
template<> inline bool JsonVariantConst::is<const char*>()const{return p->kind==Node::Text;}
template<> inline bool JsonVariantConst::is<JsonObjectConst>()const{return p->kind==Node::Object;}
template<> inline bool JsonVariantConst::is<JsonArrayConst>()const{return p->kind==Node::Array;}
inline bool JsonArrayConst::isNull()const{return !is<JsonArrayConst>();}
template<class T> T JsonVariantConst::as()const{return static_cast<T>(p->n);}
template<> inline const char* JsonVariantConst::as<const char*>()const{
 // Real ArduinoJson text lifetime is tied to document; our object retains shared ownership.
 return p->text.c_str();
}
template<> inline String JsonVariantConst::as<String>()const{return String(p->text);}
template<> inline JsonObjectConst JsonVariantConst::as<JsonObjectConst>()const{return JsonObjectConst(*this);}
template<> inline JsonArrayConst JsonVariantConst::as<JsonArrayConst>()const{return JsonArrayConst(*this);}
