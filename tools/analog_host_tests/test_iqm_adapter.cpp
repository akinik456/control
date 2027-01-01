#include "plc_adapter.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
using J=JsonVariantConst;
static int checks=0;
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); exit(1); } } while(0)
static J obj(std::initializer_list<std::pair<const std::string,J>> f){return J(std::map<std::string,J>(f));}
static J arr(std::initializer_list<J> x){return J(std::vector<J>(x));}
static J cond(int pin,const char* trigger="highLevel"){return obj({{"inputIndex",pin},{"trigger",trigger}});}
static J action(int pin){return obj({{"type","setOutput"},{"outputIndex",pin},{"outputState",true}});}
static J group(const char* id,J cs,J as,const char* logic="and"){
 return obj({{"id",id},{"logicOperator",logic},{"outputBehavior","followCondition"},
 {"runPolicy","repeat"},{"executionMode","continuous"},{"retriggerBehavior","ignore"},
 {"conditionLostBehavior","continueRunning"},{"conditions",cs},{"actions",as}});
}
static J program(int ver,J groups){return obj({{"formatVersion",ver},{"name","iqm test"},{"controlBlocks",arr({obj({{"id","b1"},{"groups",groups}})})}});}
static J one(int version,int pin,J as){return program(version,arr({group("r1",arr({cond(pin)}),arr({as}))}));}
#include "bench_fixtures.inc"
static ControlProgram p;static std::vector<LynraRule> rules;static std::vector<LynraRtcBinding> bs;static String error;
static bool converted(J j){return p.fromJson(j)&&plcConvertProgram(p,rules,bs,error);}
int main(){
 CHECK(converted(one(2,1,action(4))));CHECK(rules[0].actions[0].output_index==4);
 for(int version:{1,2,3,4}) {
     if(version==1) continue; // v1 legacy parser behavior unchanged.
     CHECK(converted(one(version,4,action(1))));
 }
 CHECK(converted(one(4,68,action(128))));
 CHECK(rules[0].conditions[0].input_index==68&&rules[0].actions[0].output_index==128);
 CHECK(converted(one(4,128,action(1))));
 CHECK(converted(one(4,97,action(128))));
 for(int v:{2,3}) {
    CHECK(!converted(one(v,65,action(1))));
    CHECK(!converted(one(v,97,action(1))));
    CHECK(!converted(one(v,1,action(97))));
 }
 for(int x:{0,5,35,64,69,96,129,256,65536}) CHECK(!converted(one(4,x,action(1))));
 for(int x:{0,5,33,34,65,96,129,256,65536}) CHECK(!converted(one(4,1,action(x))));
 CHECK(converted(one(5,1,action(1))));CHECK(!converted(one(6,1,action(1))));
 CHECK(!converted(one(4,1,obj({{"type","setOutput"},{"outputIndex","128"}}))));
 CHECK(!converted(one(4,1,obj({{"type","setOutput"}}))));
 const J counter=obj({{"type","upDownCounter"},{"outputIndex",97},{"counterInputIndex",128},
                      {"directionInputIndex",65},{"resetInputIndex",98},{"counterOn",1},{"counterOff",0}});
 CHECK(converted(one(4,128,counter)));
 auto a=rules[0].actions[0];
 CHECK(a.counter_input_index==128&&a.reset_input_index==98&&a.direction_input_index==65);
 CHECK(!converted(one(3,1,obj({{"type","upDownCounter"},{"outputIndex",1},{"counterInputIndex",128},{"directionInputIndex",0},{"resetInputIndex",0}}))));
 CHECK(!converted(one(4,1,obj({{"type","upDownCounter"},{"outputIndex",97},{"counterInputIndex",128},{"directionInputIndex",0},{"resetInputIndex",int64_t(4294967299LL)}}))));
 CHECK(!converted(one(4,1,obj({{"type","upDownCounter"},{"outputIndex",97},{"counterInputIndex",128},{"directionInputIndex",128},{"resetInputIndex",0}}))));
 const J hours=obj({{"type","hoursCounter"},{"outputIndex",98},{"hoursEnableInputIndex",65},{"resetInputIndex",66},{"hoursResetAllInputIndex",128},{"hoursTargetMs",1000}});
 CHECK(converted(one(4,65,hours)));
 a=rules[0].actions[0];CHECK(a.hours_enable_input_index==65&&a.hours_reset_all_input_index==128&&a.reset_input_index==66);
 const J threshold=obj({{"type","thresholdTrigger"},{"outputIndex",98},{"thresholdInputIndex",128},{"thresholdGateMs",1000},{"thresholdOn",1},{"thresholdOff",0}});
 CHECK(converted(one(4,128,threshold)));CHECK(rules[0].actions[0].threshold_input_index==128);
 const J timer=obj({{"type","onOffDelay"},{"outputIndex",127},{"timerTHMs",100},{"timerTLMs",0},{"resetInputIndex",0}});
 CHECK(converted(program(4,arr({
   group("a",arr({cond(1),cond(1,"lowLevel")}),arr({action(128)}),"or"),
   group("b",arr({cond(128)}),arr({action(1)})),
   group("c",arr({cond(65)}),arr({action(2)})),
   group("d",arr({cond(128)}),arr({timer})),
   group("e",arr({cond(127)}),arr({action(3)})),
   group("f",arr({cond(128)}),arr({counter})),
   group("g",arr({cond(97)}),arr({action(4)}))
 }))));
 auto e=lynra_plc_create();CHECK(e);
 CHECK(lynra_plc_load_rules_rtc(e,rules.data(),rules.size(),bs.data(),bs.size()));
 for(int t=0;t<120;t++) CHECK(lynra_plc_scan(e,t,0));
 // Direction Q1 is false at first sample of M32; counter starts at +1.
 CHECK(lynra_plc_get_outputs(e)==15);
 CHECK(lynra_plc_get_markers(e)==(UINT32_C(1)<<31|UINT32_C(1)<<30|1));
 lynra_plc_destroy(e);
 const J weekly=obj({{"inputIndex",34},{"trigger","highLevel"},{"rtc",obj({{"type","weekly"},{"weekdays",127},{"startSecond",0},{"endSecond",86400}})}});
 CHECK(converted(program(4,arr({group("rtc",arr({weekly,cond(128)}),arr({action(97)}))}))));
 CHECK(bs.size()==1&&rules[0].actions[0].output_index==97);
 for(int k=0;k<3;k++){
    CHECK(converted(k==0?chainA():k==1?chainB():capacity()));
    e=lynra_plc_create();CHECK(e);
    CHECK(lynra_plc_load_rules_rtc(e,rules.data(),rules.size(),bs.data(),bs.size()));
    for(uint64_t t=0;t<=4000;t+=10) CHECK(lynra_plc_scan(e,t,0));
    CHECK(lynra_plc_get_outputs(e)==(k==1?7u:15u));
    if(k==2) CHECK(lynra_plc_get_markers(e)==UINT32_MAX);
    lynra_plc_destroy(e);
 }
 puts("IQM adapter PASS (typed DOM mock)");
 printf("Checks: %d\n",checks);
}
