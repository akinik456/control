#include "lynra_PLC_engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define U(x) ((int64_t)(x)*LYNRA_ANALOG_SCALE)
#define CHECK(x) do { ++checks; if (!(x)) {fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); exit(1);} } while(0)
static unsigned checks;
static LynraPlcEngine *e;
static LynraAnalogFrame a;
static LynraRule rule(unsigned source,unsigned target,LynraActionType type) {
 LynraRule r={0};r.logic_operator=LYNRA_LOGIC_AND;r.run_policy=LYNRA_RUN_REPEAT;
 r.condition_count=1;r.conditions[0]=(LynraCondition){source,LYNRA_TRIGGER_HIGH};
 r.action_count=1;r.actions[0].type=type;r.actions[0].output_index=target;return r;
}
static LynraAnalogBinding binding(unsigned rule,unsigned cond,unsigned channel,unsigned op,int64_t lo,int64_t hi,int64_t h) {
 LynraAnalogBinding b={rule,cond,channel,op,lo,hi,h};return b;
}
static void scan(uint64_t ms,uint32_t inputs,uint32_t q,uint32_t faults) {
 CHECK(lynra_plc_scan_ex(e,ms,inputs,NULL,NULL,&a));
 if (lynra_plc_get_outputs(e)!=q) fprintf(stderr,"t=%llu Q=%x expected=%x\n",(unsigned long long)ms,lynra_plc_get_outputs(e),q);
 CHECK(lynra_plc_get_outputs(e)==q);
 CHECK(lynra_plc_get_analog_fault_mask(e)==faults);
}
static void cmp(LynraAnalogBinding b,int64_t v,bool prev,bool expected) {
 LynraAnalogFrame f={.valid_mask=1};f.values[0]=v;bool result;
 CHECK(lynra_analog_compare(&b,&f,prev,&result)&&result==expected);
}
static void test_scale(void) {
 int64_t v;
 CHECK(lynra_analog_scale_raw(LYNRA_ANALOG_4_20MA,4000,0,U(200),&v)&&v==0);
 CHECK(lynra_analog_scale_raw(LYNRA_ANALOG_4_20MA,12000,0,U(200),&v)&&v==U(100));
 CHECK(lynra_analog_scale_raw(LYNRA_ANALOG_4_20MA,20000,0,U(750),&v)&&v==U(750));
 CHECK(lynra_analog_scale_raw(LYNRA_ANALOG_4_20MA,12000,U(-50),U(150),&v)&&v==U(50));
 CHECK(lynra_analog_scale_raw(LYNRA_ANALOG_0_10V,5000000,0,U(750),&v)&&v==U(375));
 CHECK(lynra_analog_scale_raw(LYNRA_ANALOG_0_10V,2500000,U(200),0,&v)&&v==U(150));
 CHECK(lynra_analog_scale_raw(LYNRA_ANALOG_0_10V,10000000,-LYNRA_ANALOG_LIMIT,LYNRA_ANALOG_LIMIT,&v)&&v==LYNRA_ANALOG_LIMIT);
 CHECK(lynra_analog_scale_raw(LYNRA_ANALOG_0_10V,5000000,-LYNRA_ANALOG_LIMIT,LYNRA_ANALOG_LIMIT,&v)&&v==0);
 CHECK(!lynra_analog_scale_raw(LYNRA_ANALOG_4_20MA,3999,0,U(200),&v));
 CHECK(!lynra_analog_scale_raw(LYNRA_ANALOG_0_10V,10000001,0,U(200),&v));
 CHECK(!lynra_analog_scale_raw(2,0,0,U(200),&v));
 CHECK(!lynra_analog_scale_raw(0,0,0,0,&v));
 puts("SCALE: 4-20 mA / 0-10 V, negative/reverse span, limits PASS");
}
static void test_compare(void) {
 LynraAnalogBinding b=binding(0,0,1,LYNRA_ANALOG_GE,U(120),0,U(5));
 cmp(b,U(119),false,false);cmp(b,U(120),false,true);
 cmp(b,U(119),true,true);cmp(b,U(115),true,false);
 b.op=LYNRA_ANALOG_GT;cmp(b,U(120),false,false);cmp(b,U(120)+1,false,true);
 b.op=LYNRA_ANALOG_LE;cmp(b,U(120),false,true);cmp(b,U(124),true,true);cmp(b,U(125),true,false);
 b.op=LYNRA_ANALOG_LT;cmp(b,U(120),false,false);cmp(b,U(120)-1,false,true);
 b.op=LYNRA_ANALOG_BETWEEN;b.low=U(10);b.high=U(30);b.hysteresis=U(2);
 cmp(b,U(9),false,false);cmp(b,U(10),false,true);cmp(b,U(31),true,true);cmp(b,U(32),true,false);cmp(b,U(8),true,false);
 b.op=LYNRA_ANALOG_OUTSIDE;
 cmp(b,U(9),false,true);cmp(b,U(10),false,false);cmp(b,U(11),true,true);cmp(b,U(12),true,false);
 cmp(b,U(29),true,true);cmp(b,U(28),true,false);
 b.hysteresis=0;cmp(b,U(10),true,false);
 b.hysteresis=U(11);CHECK(!lynra_analog_binding_valid(&b));
 b=binding(0,0,1,LYNRA_ANALOG_GE,U(0),0,0);
 cmp(b,0,false,true);cmp(b,-1,true,false);
 LynraAnalogFrame invalid={0};bool active=true;
 CHECK(!lynra_analog_compare(&b,&invalid,true,&active)&&!active);
 invalid.valid_mask=1;invalid.values[0]=INT64_MAX;
 CHECK(!lynra_analog_compare(&b,&invalid,true,&active)&&!active);
 puts("SIX COMPARATORS + HYSTERESIS BOUNDARIES + INVALID SAMPLE PASS");
}
static void test_engine(void) {
 LynraRule r[2]={rule(LYNRA_PLC_ANALOG_INPUT,1,LYNRA_TIMER_ON_OFF_DELAY),
                 rule(2,2,LYNRA_OUTPUT_ON)};
 r[0].condition_count=2;r[0].conditions[1]=(LynraCondition){1,LYNRA_TRIGGER_HIGH};
 r[0].actions[0].th_ms=3000;r[0].actions[0].tl_ms=0;
 LynraAnalogBinding b=binding(0,0,1,LYNRA_ANALOG_GE,U(120),0,U(5));
 CHECK(!lynra_plc_load_rules(e,r,2));
 CHECK(!lynra_plc_load_rules_ex(e,r,2,NULL,0,&b,0));
 CHECK(lynra_plc_load_rules_ex(e,r,2,NULL,0,&b,1));
 a.valid_mask=1;a.values[0]=U(119);
 scan(0,3,2,0);
 a.values[0]=U(120);scan(100,3,2,0);scan(3099,3,2,0);scan(3100,3,3,0);
 a.values[0]=U(117);scan(3200,3,3,0);
 a.values[0]=U(115);scan(3300,3,2,0);
 a.values[0]=U(121);scan(3400,3,2,0);
 a.valid_mask=0;scan(4000,3,2,1);
 a.valid_mask=1;a.values[0]=U(117);scan(4100,3,2,0); /* latch cleared on loss */
 a.values[0]=U(121);scan(4200,3,2,0);scan(7200,3,3,0);
 scan(7300,2,2,0);
 /* Old API without analog data must report a fault, not leave stale Q. */
 CHECK(lynra_plc_scan(e,7400,3)&&lynra_plc_get_outputs(e)==2&&lynra_plc_get_analog_fault_mask(e)==1);
 /* Failed loads retain previous program. */
 LynraAnalogBinding bad=b;bad.channel=9;
 CHECK(!lynra_plc_load_rules_ex(e,r,2,NULL,0,&bad,1));
 LynraAnalogBinding dup[2]={b,b};CHECK(!lynra_plc_load_rules_ex(e,r,2,NULL,0,dup,2));
 bad=b;bad.condition_index=1;CHECK(!lynra_plc_load_rules_ex(e,r,2,NULL,0,&bad,1));
 r[0].conditions[0].trigger=LYNRA_TRIGGER_RISING;CHECK(!lynra_plc_load_rules_ex(e,r,2,NULL,0,&b,1));
 r[0].conditions[0].trigger=LYNRA_TRIGGER_HIGH;
 scan(7500,3,2,0);scan(10500,3,3,0);
 puts("A1 >= 120 AND I1 -> 3s Q1; fault/reset/load validation PASS");
}
static void test_mixed(void) {
 // A1 controls separate thresholds; A8 proves expansion support.
 LynraRule r[3]={rule(LYNRA_PLC_ANALOG_INPUT,1,LYNRA_OUTPUT_ON),
                 rule(LYNRA_PLC_ANALOG_INPUT,2,LYNRA_OUTPUT_ON),
                 rule(LYNRA_PLC_ANALOG_INPUT,3,LYNRA_OUTPUT_ON)};
 LynraAnalogBinding b[3]={binding(0,0,1,LYNRA_ANALOG_GE,U(120),0,U(5)),
                        binding(1,0,1,LYNRA_ANALOG_GE,U(130),0,U(1)),
                        binding(2,0,8,LYNRA_ANALOG_LE,U(-5),0,U(2))};
 CHECK(lynra_plc_load_rules_ex(e,r,3,NULL,0,b,3));
 a.valid_mask=129;a.values[0]=U(120);a.values[7]=U(-5);
 scan(0,0,5,0);a.values[0]=U(130);scan(1,0,7,0);
 a.values[0]=U(128);scan(2,0,5,0);
 a.valid_mask=1;scan(3,0,1,4);
 lynra_plc_reset(e);a.values[0]=U(117);scan(0,0,0,4);
 // RTC + analog + digital in a single expression.
 LynraRule mix=rule(LYNRA_PLC_ANALOG_INPUT,1,LYNRA_OUTPUT_ON);
 mix.condition_count=3;mix.conditions[1]=(LynraCondition){LYNRA_PLC_RTC_INPUT,LYNRA_TRIGGER_HIGH};
 mix.conditions[2]=(LynraCondition){1,LYNRA_TRIGGER_HIGH};
 mix.expression_count=5;
 mix.expression[0]=(LynraExprToken){LYNRA_EXPR_CONDITION,0};
 mix.expression[1]=(LynraExprToken){LYNRA_EXPR_CONDITION,1};
 mix.expression[2]=(LynraExprToken){LYNRA_EXPR_AND,0};
 mix.expression[3]=(LynraExprToken){LYNRA_EXPR_CONDITION,2};
 mix.expression[4]=(LynraExprToken){LYNRA_EXPR_AND,0};
 LynraRtcBinding rtc={.rule_index=0,.condition_index=1,.type=LYNRA_RTC_WEEKLY,.config.weekly={127,8*3600,18*3600}};
 LynraRtcNow now={{2026,12,28},12*3600,true};
 CHECK(lynra_plc_load_rules_ex(e,&mix,1,&rtc,1,b,1));
 a.values[0]=U(120);CHECK(lynra_plc_scan_ex(e,0,1,&now,NULL,&a));CHECK(lynra_plc_get_outputs(e)==1);
 a.valid_mask=0;now.valid=false;CHECK(lynra_plc_scan_ex(e,1,1,&now,NULL,&a));
 CHECK(lynra_plc_get_outputs(e)==0&&lynra_plc_get_rtc_fault_mask(e)==1&&lynra_plc_get_analog_fault_mask(e)==1);
 // OR/NOT and another writer cannot mask invalid sample.
 LynraRule shared[2]={rule(LYNRA_PLC_ANALOG_INPUT,1,LYNRA_OUTPUT_ON),rule(1,1,LYNRA_OUTPUT_ON)};
 shared[0].logic_operator=LYNRA_LOGIC_NOT;
 CHECK(lynra_plc_load_rules_ex(e,shared,2,NULL,0,b,1));
 scan(0,1,0,1);
 CHECK(lynra_plc_load_rules(e,&shared[1],1));CHECK(lynra_plc_scan(e,0,1));
 CHECK(lynra_plc_get_outputs(e)==1&&lynra_plc_get_analog_fault_mask(e)==0);
 puts("A1/A8 independent latches, RTC + RPN + digital, legacy reload PASS");
}
int main(void) {
 test_scale();test_compare();e=lynra_plc_create();CHECK(e);
 test_engine();test_mixed();lynra_plc_destroy(e);
 printf("ANALOG ENGINE PASS (%u assertions)\n",checks);return 0;
}
