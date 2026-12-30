#include "lynra_PLC_engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define H(h,m) ((h)*3600u+(m)*60u)
static unsigned checks;
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); return EXIT_FAILURE; } } while(0)
static LynraRule rule(unsigned input, unsigned output, LynraActionType action) {
 LynraRule r = {0};
 r.condition_count=1; r.conditions[0]=(LynraCondition){input,LYNRA_TRIGGER_HIGH};
 r.action_count=1; r.actions[0].type=action; r.actions[0].output_index=output;
 return r;
}
int main(void) {
 LynraPlcEngine *e=lynra_plc_create();
 CHECK(e);
 LynraRtcNow now={{2026,12,28},H(7,59),true}; /* Monday */
 LynraRtcLocation loc={39.93,32.86,180,true};
 LynraRule rules[4]={rule(LYNRA_PLC_RTC_INPUT,1,LYNRA_OUTPUT_ON),
                     rule(1,2,LYNRA_OUTPUT_ON),
                     rule(LYNRA_PLC_RTC_INPUT,3,LYNRA_OUTPUT_ON),
                     rule(LYNRA_PLC_RTC_INPUT,4,LYNRA_OUTPUT_ON)};
 LynraRtcBinding b[3]={
  {.rule_index=0,.condition_index=0,.type=LYNRA_RTC_WEEKLY,.config.weekly={127,H(8,0),H(18,0)}},
  {.rule_index=2,.condition_index=0,.type=LYNRA_RTC_CALENDAR,.config.calendar={LYNRA_RTC_CAL_ONCE,{2026,12,28},{2026,12,31}}},
  {.rule_index=3,.condition_index=0,.type=LYNRA_RTC_ASTRONOMICAL,.config.astronomical={127,{LYNRA_RTC_SUNSET,0},{LYNRA_RTC_SUNRISE,0}}}
 };
 CHECK(!lynra_plc_load_rules(e,rules,4));
 CHECK(!lynra_plc_load_rules_rtc(e,rules,4,b,2));
 CHECK(lynra_plc_load_rules_rtc(e,rules,4,b,3));
 CHECK(lynra_plc_scan_rtc(e,0,1,&now,&loc));
 CHECK(lynra_plc_get_outputs(e)==14);
 CHECK(lynra_plc_get_rtc_fault_mask(e)==0);
 now.second_of_day=H(12,0);
 CHECK(lynra_plc_scan_rtc(e,10,1,&now,&loc));
 CHECK(lynra_plc_get_outputs(e)==7);
 now.second_of_day=H(23,0);
 CHECK(lynra_plc_scan_rtc(e,20,0,&now,&loc));
 CHECK(lynra_plc_get_outputs(e)==12);
 now.valid=false;
 CHECK(lynra_plc_scan_rtc(e,30,1,&now,&loc));
 CHECK(lynra_plc_get_outputs(e)==2);
 CHECK(lynra_plc_get_rtc_fault_mask(e)==13);
 now.valid=true; now.second_of_day=H(12,0);
 CHECK(lynra_plc_scan_rtc(e,40,1,&now,NULL));
 CHECK(lynra_plc_get_outputs(e)==7);
 CHECK(lynra_plc_get_rtc_fault_mask(e)==8);
 CHECK(lynra_plc_scan_rtc(e,50,1,&now,&loc));
 CHECK(lynra_plc_get_rtc_fault_mask(e)==0);
 loc.latitude_deg=89;
 CHECK(lynra_plc_scan_rtc(e,60,1,&now,&loc));
 CHECK(lynra_plc_get_rtc_fault_mask(e)==8);
 loc.latitude_deg=39.93;
 CHECK(lynra_plc_scan_rtc(e,70,1,&now,&loc));
 CHECK(lynra_plc_get_rtc_fault_mask(e)==0);
 CHECK(lynra_plc_scan(e,80,1));
 CHECK(lynra_plc_get_outputs(e)==2);
 CHECK(lynra_plc_get_rtc_fault_mask(e)==13);
 CHECK(!lynra_plc_scan_rtc(e,79,0,&now,&loc));
 CHECK(lynra_plc_get_outputs(e)==2);
 /* Load failure must leave last good program intact. */
 LynraRtcBinding bad[3]; memcpy(bad,b,sizeof b); bad[0].config.weekly.weekdays=0;
 CHECK(!lynra_plc_load_rules_rtc(e,rules,4,bad,3));
 memcpy(bad,b,sizeof b); bad[1]=bad[0];
 CHECK(!lynra_plc_load_rules_rtc(e,rules,4,bad,3));
 memcpy(bad,b,sizeof b); bad[1].condition_index=3;
 CHECK(!lynra_plc_load_rules_rtc(e,rules,4,bad,3));
 memcpy(bad,b,sizeof b); bad[1].rule_index=1;
 CHECK(!lynra_plc_load_rules_rtc(e,rules,4,bad,3));
 CHECK(lynra_plc_scan_rtc(e,90,1,&now,&loc));
 CHECK(lynra_plc_get_outputs(e)==7);
 /* Multiple RTC sources in one expression with physical condition:
    weekly AND calendar AND NOT I1. Binding order need not match condition order. */
 LynraRule mix=rule(LYNRA_PLC_RTC_INPUT,1,LYNRA_OUTPUT_ON);
 mix.condition_count=3;
 mix.conditions[1]=(LynraCondition){1,LYNRA_TRIGGER_HIGH};
 mix.conditions[2]=(LynraCondition){LYNRA_PLC_RTC_INPUT,LYNRA_TRIGGER_HIGH};
 mix.expression_count=6;
 mix.expression[0]=(LynraExprToken){LYNRA_EXPR_CONDITION,0};
 mix.expression[1]=(LynraExprToken){LYNRA_EXPR_CONDITION,2};
 mix.expression[2]=(LynraExprToken){LYNRA_EXPR_AND,0};
 mix.expression[3]=(LynraExprToken){LYNRA_EXPR_CONDITION,1};
 mix.expression[4]=(LynraExprToken){LYNRA_EXPR_NOT,0};
 mix.expression[5]=(LynraExprToken){LYNRA_EXPR_AND,0};
 LynraRtcBinding mb[2]={b[1],b[0]};
 mb[0].rule_index=0; mb[0].condition_index=2;
 CHECK(lynra_plc_load_rules_rtc(e,&mix,1,mb,2));
 CHECK(lynra_plc_scan_rtc(e,0,0,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==1);
 CHECK(lynra_plc_scan_rtc(e,1,1,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==0);
 now.date.day=27;
 CHECK(lynra_plc_scan_rtc(e,2,0,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==0);
 now.date.day=28;
 /* Unknown must not be inverted by NOT, LOW, NOR, or output OFF. */
 LynraRule neg=rule(LYNRA_PLC_RTC_INPUT,1,LYNRA_OUTPUT_ON);
 neg.logic_operator=LYNRA_LOGIC_NOT;
 CHECK(lynra_plc_load_rules_rtc(e,&neg,1,b,1));
 now.second_of_day=H(6,0);
 CHECK(lynra_plc_scan_rtc(e,0,0,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==1);
 CHECK(lynra_plc_scan_rtc(e,1,0,NULL,&loc)); CHECK(lynra_plc_get_outputs(e)==0);
 neg.logic_operator=LYNRA_LOGIC_AND; neg.conditions[0].trigger=LYNRA_TRIGGER_LOW;
 CHECK(lynra_plc_load_rules_rtc(e,&neg,1,b,1));
 CHECK(lynra_plc_scan_rtc(e,0,0,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==1);
 CHECK(lynra_plc_scan(e,1,0)); CHECK(lynra_plc_get_outputs(e)==0);
 neg.conditions[0].trigger=LYNRA_TRIGGER_HIGH; neg.actions[0].type=LYNRA_OUTPUT_OFF;
 CHECK(lynra_plc_load_rules_rtc(e,&neg,1,b,1));
 CHECK(lynra_plc_scan_rtc(e,0,0,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==1);
 CHECK(lynra_plc_scan(e,1,0)); CHECK(lynra_plc_get_outputs(e)==0);
 /* Cancel a pending WAIT on time loss; restart fresh on recovery. */
 LynraRule seq=rule(LYNRA_PLC_RTC_INPUT,1,LYNRA_OUTPUT_SET);
 seq.action_count=2; seq.actions[1]=seq.actions[0];
 seq.actions[0]=(LynraAction){.type=LYNRA_CMD_WAIT,.t_ms=100};
 now.second_of_day=H(12,0);
 CHECK(lynra_plc_load_rules_rtc(e,&seq,1,b,1));
 CHECK(lynra_plc_scan_rtc(e,0,0,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==0);
 CHECK(lynra_plc_scan_rtc(e,50,0,NULL,&loc));
 CHECK(lynra_plc_scan_rtc(e,200,0,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==0);
 CHECK(lynra_plc_scan_rtc(e,299,0,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==0);
 CHECK(lynra_plc_scan_rtc(e,300,0,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==1);
 CHECK(lynra_plc_scan(e,301,0)); CHECK(lynra_plc_get_outputs(e)==0);
 /* ON delay uses monotonic milliseconds, not civil clock. */
 LynraRule timer=rule(LYNRA_PLC_RTC_INPUT,1,LYNRA_TIMER_ON_OFF_DELAY);
 timer.actions[0].th_ms=100;
 CHECK(lynra_plc_load_rules_rtc(e,&timer,1,b,1));
 CHECK(lynra_plc_scan_rtc(e,0,0,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==0);
 now.second_of_day=H(15,0);
 CHECK(lynra_plc_scan_rtc(e,99,0,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==0);
 CHECK(lynra_plc_scan_rtc(e,100,0,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==1);
 CHECK(lynra_plc_scan(e,101,0)); CHECK(lynra_plc_get_outputs(e)==0);
 CHECK(lynra_plc_scan_rtc(e,102,0,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==0);
 /* Disallowed ambiguous modes; no impact on legacy action types. */
 timer.conditions[0].trigger=LYNRA_TRIGGER_RISING;
 CHECK(!lynra_plc_load_rules_rtc(e,&timer,1,b,1));
 timer.conditions[0].trigger=LYNRA_TRIGGER_HIGH;
 timer.logic_operator=LYNRA_LOGIC_AND_EDGE;
 CHECK(!lynra_plc_load_rules_rtc(e,&timer,1,b,1));
 timer.logic_operator=LYNRA_LOGIC_AND;
 timer.actions[0].virtual_start=1;
 CHECK(!lynra_plc_load_rules_rtc(e,&timer,1,b,1));
 timer.actions[0].virtual_start=0;
 timer.actions[0].type=LYNRA_COUNTER_HOURS;
 CHECK(!lynra_plc_load_rules_rtc(e,&timer,1,b,1));
 /* Fault output precedence even if a later physical rule commands ON. */
 LynraRule shared[2]={rule(LYNRA_PLC_RTC_INPUT,1,LYNRA_OUTPUT_ON),rule(1,1,LYNRA_OUTPUT_ON)};
 CHECK(lynra_plc_load_rules_rtc(e,shared,2,b,1));
 CHECK(lynra_plc_scan(e,0,1)); CHECK(lynra_plc_get_outputs(e)==0);
 CHECK(lynra_plc_scan_rtc(e,1,1,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==1);
 /* Reset retains bindings. Loading old program removes all bindings. */
 lynra_plc_reset(e);
 CHECK(lynra_plc_scan_rtc(e,0,1,&now,&loc)); CHECK(lynra_plc_get_outputs(e)==1);
 CHECK(lynra_plc_load_rules(e,&rules[1],1));
 CHECK(lynra_plc_scan(e,0,1)); CHECK(lynra_plc_get_outputs(e)==2);
 CHECK(lynra_plc_get_rtc_fault_mask(e)==0);
 lynra_plc_destroy(e);
 e=lynra_plc_create(); CHECK(e); CHECK(lynra_plc_load_rules(e,NULL,0));
 lynra_plc_destroy(e);
 printf("PASS: %u RTC engine checks\n",checks);
 return EXIT_SUCCESS;
}
