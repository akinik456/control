#include "plc_manager.h"
#include "plc_adapter.h"
#include "hardware_profile.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
using J=JsonVariantConst;
FakeSerial Serial;
HostEsp ESP;
uint32_t hostMs=100;
namespace HardwareProfile {uint32_t inputs=0,outputs=0;}
namespace DeviceConfig {
uint8_t kInputCount=4,kOutputCount=4;
static bool hold=false, writeOK=true;
bool hardwareReady(){return true;}
bool commissioningHold(){return hold;}
bool setCommissioningHold(bool v){if(!writeOK)return false;hold=v;return true;}
bool validIoSettings(const IoSettings&){return true;}
}
bool plcRunAtBoot();
static int checks=0;
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); exit(1); } } while(0)
static J obj(std::initializer_list<std::pair<const std::string,J>> f){return J(std::map<std::string,J>(f));}
static J arr(std::initializer_list<J> x){return J(std::vector<J>(x));}
static J analog(int64_t low=120000000, int64_t h=5000000, int channel=1,
    const char* unit="bar", const char* trigger="highLevel", bool negated=false) {
 return obj({{"inputIndex",35},{"expectedState",true},{"trigger",trigger},{"negated",negated},
  {"analog",obj({{"channel",channel},{"op","ge"},{"low",low},{"high",0},{"hysteresis",h},{"unit",unit}})}});
}
static J digital(){return obj({{"inputIndex",1},{"trigger","highLevel"}});}
static J action(int pin=1){return obj({{"type","setOutput"},{"outputIndex",pin},{"outputState",true}});}
static J config(const char* type="current",int64_t lo=0,int64_t hi=200000000,int channel=1,const char* unit="bar",int decimals=1){
 return obj({{"channel",channel},{"type",type},{"engineeringMin",lo},{"engineeringMax",hi},{"unit",unit},{"decimals",decimals}});
}
static J group(const char* id,J cs,J as,const char* logic="and"){
 return obj({{"id",id},{"logicOperator",logic},{"outputBehavior","followCondition"},
 {"runPolicy","repeat"},{"executionMode","continuous"},{"retriggerBehavior","ignore"},
 {"conditionLostBehavior","continueRunning"},{"conditions",cs},{"actions",as}});
}
static J program(J groups,J settings=J(),int version=5){
 return obj({{"formatVersion",version},{"name","analog test"},{"analogInputs",settings},
 {"controlBlocks",arr({obj({{"id","b1"},{"groups",groups}})})}});
}
static J one(J condition,J settings=arr({config()}),int version=5,J a=action()){
 return program(arr({group("r1",arr({condition}),arr({a}))}),settings,version);
}
static bool converted(J json){
 ControlProgram p;String error;std::vector<LynraRule> rules;
 std::vector<LynraRtcBinding> rtc;std::vector<LynraAnalogBinding> analogs;
 return p.fromJson(json)&&plcConvertProgram(p,rules,rtc,analogs,error);
}
static ControlProgram parse(J json){ControlProgram p;CHECK(p.fromJson(json));return p;}
static PlcTestSnapshot snap(){PlcTestSnapshot s{};CHECK(plcTestRead(s,false));return s;}
static PlcAnalogSnapshot analogSnap(){PlcAnalogSnapshot s{};CHECK(plcReadAnalogSnapshot(s));return s;}
static void scan(){hostMs+=10;plcLoop();}
static void expect(uint32_t mask){
 scan();const auto s=snap();CHECK(s.programOutputs==mask);CHECK(s.physicalOutputs==0);
}
static void install(J j) {
 CHECK(plcGetStatus()==0);auto p=parse(j);CHECK(plcBeginProgramming(false));
 CHECK(plcPreflightProgram(p));CHECK(plcLoadProgram(p));CHECK(plcFinishProgramming(false));CHECK(plcGetStatus()==0);
}
int main(){
 CHECK(converted(one(analog())));
 CHECK(!converted(one(analog(),J())));
 CHECK(!converted(one(analog(),arr({config()}),4)));
 CHECK(!converted(one(analog(120000000,5000000,2))));
 CHECK(!converted(one(analog(),arr({config("current",0,200000000,2)}))));
 CHECK(!converted(one(analog(),arr({config(),config()}))));
 CHECK(!converted(one(analog(),arr({config("bad")}))));
 CHECK(!converted(one(analog(),arr({config("current",0,0)}))));
 CHECK(!converted(one(analog(),arr({config("current",0,LYNRA_ANALOG_LIMIT+1)}))));
 CHECK(!converted(one(analog(),arr({config("current",0,200000000,1,"bar",7)}))));
 CHECK(!converted(one(analog(120000000,5000000,1,"C"))));
 CHECK(!converted(one(analog(120000000,-1))));
 CHECK(!converted(one(analog(120000000,5000000,1,"bar","lowLevel"))));
 CHECK(!converted(one(analog(120000000,5000000,1,"bar","highLevel",true))));
 CHECK(!converted(one(analog(),arr({config()}),5,obj({{"type","onOffDelay"},{"outputIndex",1},{"virtualStart",true}}))));
 CHECK(!converted(one(analog(),arr({config()}),5,obj({{"type","upDownCounter"},{"outputIndex",1}}))));
 CHECK(converted(one(digital(),J(),2)));
 CHECK(converted(one(digital(),J(),4)));
 CHECK(converted(one(digital(),arr({config()}),5)));
 CHECK(converted(one(analog(-50000000,0,1,"C"),arr({config("voltage",-50000000,150000000,1,"C")}))));
 puts("ANALOG FORMAT + PREFLIGHT PASS");

 CHECK(plcInit());auto dp=parse(one(digital(),J(),2));
 CHECK(plcLoadProgram(dp));CHECK(plcRun());HardwareProfile::inputs=1;scan();CHECK(HardwareProfile::outputs==1);
 CHECK(!plcTestSetAnalogRaw(true,13600));plcStop();CHECK(HardwareProfile::outputs==0);
 // Existing commissioning modes remain isolated.
 DeviceConfig::writeOK=false;CHECK(!plcTestBegin(PlcTestMode::Inputs));DeviceConfig::writeOK=true;
 CHECK(plcTestBegin(PlcTestMode::Inputs));CHECK(!plcTestSetAnalogRaw(true,13600));CHECK(plcTestEnd());
 CHECK(plcTestBegin(PlcTestMode::Outputs));CHECK(!plcTestSetAnalogRaw(true,13600));CHECK(plcTestSetOutput(0,true));CHECK(snap().physicalOutputs==1);
 CHECK(plcTestEnd());CHECK(snap().physicalOutputs==0);

 auto j=program(arr({group("r1",arr({analog()}),arr({action(1)})),
   group("r2",arr({analog(),digital()}),arr({action(2)}),"or")}),arr({config()}));
 install(j);
 {auto a=analogSnap();CHECK(a.configured && a.used && !a.test && !a.present && !a.valid && !a.hardwareReady);
 CHECK(a.type==1 && a.decimals==1 && a.minimum==0 && a.maximum==200000000 && std::string(a.unit)=="bar");}
 CHECK(!plcRun());CHECK(!plcRunAtBoot());CHECK(!plcTestSetAnalogRaw(true,13600));
 CHECK(plcTestBegin(PlcTestMode::Program));
 CHECK(plcTestSetInput(0,1));expect(0);CHECK(analogSnap().test && !analogSnap().present);
#if defined(LYNRA_ANALOG_BENCH) && LYNRA_ANALOG_BENCH
 for(const auto &point:std::vector<std::pair<int32_t,uint32_t>>{{13520,0},{13600,3},{13440,3},{13200,0},{13600,3},{0,0},{13600,3}}){
    CHECK(plcTestSetAnalogRaw(true,point.first));expect(point.second);
    auto a=analogSnap(); CHECK(a.test && a.benchEnabled && a.present && a.raw==point.first);
    CHECK(a.valid==(point.first!=0));
    if(point.first==13600) CHECK(a.scaled==120000000);
 }
 // Invalid analog cannot be turned true by OR with a digital input.
 CHECK(plcTestSetInput(0,2));CHECK(plcTestSetAnalogRaw(false,0));expect(0);
 CHECK(plcTestSetAnalogRaw(true,13600));expect(3);
 CHECK(!plcRun());CHECK(!plcTestSetOutput(0,true));
 hostMs+=10001;scan();CHECK(plcGetStatus()==0&&snap().physicalOutputs==0);
 CHECK(!plcTestSetAnalogRaw(true,13600));CHECK(!analogSnap().test && !analogSnap().present);CHECK(plcTestBegin(PlcTestMode::Program));expect(0);
 CHECK(plcTestEnd());
 install(one(analog(-50000000,0,1,"C"),arr({config("voltage",-50000000,150000000,1,"C")})));
 CHECK(plcTestBegin(PlcTestMode::Program));
 CHECK(plcTestSetAnalogRaw(true,0));expect(1); CHECK(analogSnap().valid && analogSnap().scaled==-50000000); // 0 V is valid.
 CHECK(plcTestSetAnalogRaw(true,10000000));expect(1);
 CHECK(plcTestSetAnalogRaw(true,-1));expect(0);
 CHECK(plcTestEnd());
 puts("ANALOG COMMISSIONING SCALE + HYSTERESIS + FAULT + OUTPUT INHIBIT PASS");
#else
 CHECK(!plcTestSetAnalogRaw(true,13600));expect(0);CHECK(!analogSnap().benchEnabled && !analogSnap().present);CHECK(plcTestEnd());
 puts("BENCH DISABLED PASS");
#endif
 install(one(digital(),J(),2));CHECK(plcRun());HardwareProfile::inputs=1;scan();CHECK(HardwareProfile::outputs==1);plcStop();
 CHECK(!analogSnap().configured && !analogSnap().used && !analogSnap().present);
 puts("ANALOG SNAPSHOT + LEGACY RESTORE + RUN PASS");
 printf("ANALOG ESP HOST PASS (%d checks)\n",checks);
}
