#include "plc_manager.h"
#include "plc_adapter.h"
#include "hardware_profile.h"
#include <cassert>
#include <cstdio>
HostSerial Serial;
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
bool plcConvertProgram(const ControlProgram&,std::vector<LynraRule>&r,std::vector<LynraRtcBinding>&,String&){
    LynraRule q{}; q.id=1;q.logic_operator=LYNRA_LOGIC_AND;q.run_policy=LYNRA_RUN_REPEAT;
    q.condition_count=1;q.conditions[0]={1,LYNRA_TRIGGER_HIGH};
    q.action_count=1;q.actions[0].type=LYNRA_OUTPUT_ON;q.actions[0].output_index=1;
    r.push_back(q);return true;
}
bool plcRunAtBoot();
static PlcTestSnapshot snap(){PlcTestSnapshot s{};assert(plcTestRead(s,false));return s;}
static void scan(){hostMs+=10;plcLoop();}
int main(){
    assert(plcInit());assert(plcLoadProgram(ControlProgram{}));assert(plcRun());
    HardwareProfile::inputs=1;scan();assert(HardwareProfile::outputs==1);
    assert(!plcTestBegin(PlcTestMode::Inputs));plcStop();
    DeviceConfig::writeOK=false;assert(!plcTestBegin(PlcTestMode::Inputs));DeviceConfig::writeOK=true;
    assert(plcTestBegin(PlcTestMode::Inputs));scan();assert(snap().physicalInputs==1&&snap().physicalOutputs==0&&snap().hold);
    assert(!plcTestSetInput(0,1));assert(!plcTestSetOutput(0,true));assert(!plcRun());assert(plcTestEnd());
    assert(plcGetStatus()==0&&!plcRunAtBoot());
    puts("INPUT TEST + HOLD PASS");
    assert(plcTestBegin(PlcTestMode::Outputs));assert(plcTestSetOutput(0,true));assert(snap().physicalOutputs==1);assert(!plcSetManualMode(true));assert(!plcSetModbusOutput(0,true));assert(!plcTestSetOutput(4,true));
    hostMs+=10001;scan();assert(plcGetStatus()==0&&snap().physicalOutputs==0&&snap().mode==PlcTestMode::None);
    puts("OUTPUT TEST + LEASE PASS");
    assert(plcApplyIoSettings({1,1,0,0}));
    assert(plcTestBegin(PlcTestMode::Program));assert(!plcTestSetOutput(0,true));
    assert(plcTestSetInput(0,1));scan();assert(snap().physicalInputs==1&&snap().effectiveInputs==0&&snap().programOutputs==0);
    assert(plcTestSetInput(0,2));scan();assert(snap().programOutputs==1&&snap().physicalOutputs==0);
    HardwareProfile::inputs=0;assert(plcTestSetInput(0,0));scan();assert(snap().effectiveInputs==0&&snap().programOutputs==0);
    assert(plcTestEnd());assert(!snap().forceMask&&!snap().physicalOutputs);assert(!plcRunAtBoot());
    puts("PROGRAM TEST + REAL ENGINE + OUTPUT INHIBIT PASS");
    assert(plcBeginProgramming(false));assert(plcLoadProgram(ControlProgram{}));assert(plcFinishProgramming(false));assert(plcGetStatus()==0&&snap().hold);
    assert(plcBeginProgramming());assert(plcLoadProgram(ControlProgram{}));assert(plcFinishProgramming());assert(plcGetStatus()==0);
    assert(plcRun());assert(!snap().hold);assert(plcGetStatus()==2);
    puts("UPLOAD STOP + EXPLICIT RUN PASS");
    plcStop();hostMs=UINT32_MAX-500;assert(plcTestBegin(PlcTestMode::Outputs));assert(plcTestSetOutput(0,true));hostMs+=10001;scan();assert(!snap().physicalOutputs&&plcGetStatus()==0);
    puts("MILLIS WRAP PASS");
}
