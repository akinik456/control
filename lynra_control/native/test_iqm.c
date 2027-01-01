#include "lynra_PLC_engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define M(n) LYNRA_PLC_MARKER(n)
#define Q(n) LYNRA_PLC_SOURCE_Q(n)
#define BIT(n) (UINT32_C(1) << ((n)-1))
static LynraPlcEngine *e;
static LynraRule rule(unsigned source, LynraConditionTrigger trigger, LynraActionType type, unsigned target) {
    LynraRule r = {0};
    r.logic_operator = LYNRA_LOGIC_AND;
    r.run_policy = LYNRA_RUN_REPEAT;
    r.condition_count = 1;
    r.conditions[0] = (LynraCondition){source, trigger};
    r.action_count = 1;
    r.actions[0].type = type;
    r.actions[0].output_index = target;
    return r;
}
static void start(LynraRule *r, size_t n) {
    e = lynra_plc_create(); CHECK(e);
    CHECK(lynra_plc_load_rules(e, r, n));
}
static void scan(uint64_t t, uint32_t i, uint32_t q, uint32_t m) {
    CHECK(lynra_plc_scan(e,t,i));
    if(lynra_plc_get_outputs(e)!=q || lynra_plc_get_markers(e)!=m)
        fprintf(stderr,"t=%llu Q=%08x M=%08x expected Q=%08x M=%08x\n",
             (unsigned long long)t,lynra_plc_get_outputs(e),lynra_plc_get_markers(e),q,m);
    CHECK(lynra_plc_get_outputs(e)==q);
    CHECK(lynra_plc_get_markers(e)==m);
}
static void finish(void) { lynra_plc_destroy(e); }
static void test_chain(void) {
    LynraRule r[] = {
       rule(M(32),LYNRA_TRIGGER_HIGH,LYNRA_OUTPUT_ON,32),
       rule(Q(32),LYNRA_TRIGGER_RISING,LYNRA_OUTPUT_SET,M(1)),
       rule(32,LYNRA_TRIGGER_HIGH,LYNRA_OUTPUT_ON,M(32)),
       rule(M(32),LYNRA_TRIGGER_FALLING,LYNRA_OUTPUT_SET,M(2))
    };
    for(unsigned order=0; order<2; order++){
        if(order){LynraRule x=r[0];r[0]=r[2];r[2]=x;}
        start(r,4);
        scan(0,BIT(32),0,BIT(32));
        scan(1,BIT(32),BIT(32),BIT(32));
        scan(2,BIT(32),BIT(32),BIT(32)|BIT(1));
        scan(3,0,BIT(32),BIT(1));
        scan(4,0,0,BIT(1)|BIT(2));
        scan(5,0,0,BIT(1)|BIT(2));
        lynra_plc_reset(e);
        CHECK(!lynra_plc_get_outputs(e) && !lynra_plc_get_markers(e));
        scan(0,0,0,0);
        finish();
    }
    puts("PASS Q/M levels/edges, high bit, rule order, reset, physical isolation");
}
static void test_fill(void) {
    LynraRule r[] = {
        rule(1,LYNRA_TRIGGER_HIGH,LYNRA_COUNTER_UP_DOWN,M(1)),
        rule(2,LYNRA_TRIGGER_HIGH,LYNRA_COUNTER_UP_DOWN,M(2)),
        rule(M(1),LYNRA_TRIGGER_HIGH,LYNRA_TIMER_WIPING_RELAY,1),
        rule(Q(1),LYNRA_TRIGGER_FALLING,LYNRA_OUTPUT_ON,M(3))
    };
    for(unsigned a=0;a<2;a++){
        r[a].actions[0].counter_input_index=a+1;
        r[a].actions[0].counter_on=a+2;
        r[a].actions[0].counter_off=0;
        r[a].actions[0].reset_input_index=M(3);
    }
    r[2].condition_count=2;
    r[2].conditions[1]=(LynraCondition){M(2),LYNRA_TRIGGER_HIGH};
    r[2].actions[0].t_ms=10000;
    start(r,4);
    uint64_t t=0;
    for(int cycle=0;cycle<2;cycle++){
        scan(t++,0,0,0);
        scan(t++,3,0,0); scan(t++,0,0,0);
        scan(t++,3,0,1); scan(t++,0,0,1);
        scan(t++,2,0,3);
        uint64_t began=t;
        scan(t++,0,1,3);
        scan(began+9999,0,1,3);
        scan(began+10000,0,0,3);
        scan(began+10001,0,0,7);
        scan(began+10002,0,0,0);
        int32_t c;
        CHECK(lynra_plc_get_counter(e,0,0,&c) && c==0);
        CHECK(lynra_plc_get_counter(e,1,0,&c) && c==0);
        t=began+10003;
    }
    finish();
    puts("PASS two counters -> AND -> 10 s conveyor -> reset both, two cycles");
}
static void test_timer_capacity(void) {
    LynraRule r[32];
    for(unsigned i=0;i<32;i++) {
        r[i]=rule(1,LYNRA_TRIGGER_HIGH,LYNRA_TIMER_ON_OFF_DELAY,M(i+1));
        r[i].actions[0].th_ms=100*(i+1);
    }
    start(r,32);
    scan(0,1,0,0);
    for(unsigned i=1;i<=32;i++){
        uint32_t p=(i==32)?UINT32_MAX:((UINT32_C(1)<<i)-1);
        scan(100*i,1,0,p);
    }
    scan(3201,0,0,0);
    finish();
    puts("PASS 32 independently timed actions, 32 marker targets");
}
static void test_parameters(void) {
    LynraRule r[] = {
        rule(1,LYNRA_TRIGGER_HIGH,LYNRA_OUTPUT_ON,M(1)),
        rule(2,LYNRA_TRIGGER_HIGH,LYNRA_OUTPUT_ON,1),
        rule(3,LYNRA_TRIGGER_HIGH,LYNRA_OUTPUT_ON,M(2)),
        rule(M(1),LYNRA_TRIGGER_HIGH,LYNRA_COUNTER_UP_DOWN,M(3)),
        rule(M(1),LYNRA_TRIGGER_HIGH,LYNRA_COUNTER_HOURS,M(4)),
        rule(4,LYNRA_TRIGGER_HIGH,LYNRA_CMD_FOLLOW,32)
    };
    r[3].actions[0].counter_input_index=M(1);
    r[3].actions[0].direction_input_index=Q(1);
    r[3].actions[0].reset_input_index=M(2);
    r[3].actions[0].counter_on=10;
    r[3].actions[0].counter_off=0;
    r[4].actions[0].hours_enable_input_index=Q(1);
    r[4].actions[0].hours_reset_all_input_index=M(2);
    r[4].actions[0].hours_target_ms=1000;
    r[5].actions[0].follow_input_index=M(1);
    start(r,6);
    scan(0,9,0,1); scan(1,9,BIT(32),1);
    int32_t c;
    CHECK(lynra_plc_get_counter(e,3,0,&c)&&c==1);
    scan(2,10,1|BIT(32),0);
    scan(3,10,1,0);
    scan(4,11,1,1);
    scan(5,11,1|BIT(32),1);
    CHECK(lynra_plc_get_counter(e,3,0,&c)&&c==0);
    scan(1005,11,1|BIT(32),1|BIT(4));
    uint64_t elapsed,total;
    CHECK(lynra_plc_get_hours(e,4,0,&elapsed,&total)&&elapsed>=1000);
    scan(1006,15,1|BIT(32),3|BIT(4));
    scan(1007,15,1|BIT(32),3);
    CHECK(lynra_plc_get_hours(e,4,0,&elapsed,&total)&&elapsed==0&&total==0);
    finish();
    puts("PASS CNT=M, DIR=Q, RESET=M, EN=Q, RESET_ALL=M, FOLLOW=M");
}
static void test_invalid(void) {
    LynraRule r=rule(1,LYNRA_TRIGGER_HIGH,LYNRA_OUTPUT_ON,1);
    start(&r,1); scan(0,1,1,0);
    unsigned invalid_sources[]={0,35,64,129,255};
    for(size_t i=0;i<sizeof invalid_sources/sizeof *invalid_sources;i++){
        r.conditions[0].input_index=invalid_sources[i];
        CHECK(!lynra_plc_load_rules(e,&r,1));
    }
    r.conditions[0].input_index=1;
    unsigned invalid_targets[]={0,33,34,65,96,129,255};
    for(size_t i=0;i<sizeof invalid_targets/sizeof *invalid_targets;i++){
        r.actions[0].output_index=invalid_targets[i];
        CHECK(!lynra_plc_load_rules(e,&r,1));
    }
    r=rule(1,LYNRA_TRIGGER_HIGH,LYNRA_COUNTER_UP_DOWN,M(1));
    r.actions[0].counter_input_index=129;
    CHECK(!lynra_plc_load_rules(e,&r,1));
    r.actions[0].counter_input_index=1;r.actions[0].reset_input_index=255;
    CHECK(!lynra_plc_load_rules(e,&r,1));
    scan(1,1,1,0);finish();
    puts("PASS invalid address rejection; old program intact");
}
static void test_rtc_rpn(void) {
    LynraRule r[] = {
        rule(1,LYNRA_TRIGGER_HIGH,LYNRA_OUTPUT_ON,M(32)),
        rule(LYNRA_PLC_RTC_INPUT,LYNRA_TRIGGER_HIGH,LYNRA_OUTPUT_ON,M(31)),
        rule(M(31),LYNRA_TRIGGER_HIGH,LYNRA_OUTPUT_ON,32)
    };
    r[1].condition_count=2;
    r[1].conditions[1]=(LynraCondition){M(32),LYNRA_TRIGGER_HIGH};
    r[1].expression_count=3;
    r[1].expression[0]=(LynraExprToken){LYNRA_EXPR_CONDITION,0};
    r[1].expression[1]=(LynraExprToken){LYNRA_EXPR_CONDITION,1};
    r[1].expression[2]=(LynraExprToken){LYNRA_EXPR_AND,0};
    LynraRtcBinding b={.rule_index=1,.condition_index=0,.type=LYNRA_RTC_WEEKLY,
        .config.weekly={127,28800,64800}};
    LynraRtcNow now={{2026,12,28},36000,true};
    e=lynra_plc_create(); CHECK(e);
    CHECK(lynra_plc_load_rules_rtc(e,r,3,&b,1));
    CHECK(lynra_plc_scan_rtc(e,0,1,&now,NULL));
    CHECK(lynra_plc_get_markers(e)==BIT(32));
    CHECK(lynra_plc_scan_rtc(e,1,1,&now,NULL));
    CHECK(lynra_plc_get_markers(e)==(BIT(32)|BIT(31)));
    CHECK(lynra_plc_get_outputs(e)==0);
    CHECK(lynra_plc_scan_rtc(e,2,1,&now,NULL));
    CHECK(lynra_plc_get_outputs(e)==BIT(32));
    CHECK(lynra_plc_scan_rtc(e,3,1,NULL,NULL));
    CHECK(lynra_plc_get_rtc_fault_mask(e)==BIT(2));
    CHECK(lynra_plc_get_markers(e)==BIT(32));
    CHECK(lynra_plc_get_outputs(e)==BIT(32)); /* consumer sees prior snapshot */
    CHECK(lynra_plc_scan_rtc(e,4,1,NULL,NULL));
    CHECK(lynra_plc_get_outputs(e)==0);
    finish(); puts("PASS RTC + M RPN, invalid RTC clears M and propagates next scan");
}
static void test_threshold_source(void) {
    LynraRule r[] = {
        rule(1,LYNRA_TRIGGER_HIGH,LYNRA_OUTPUT_ON,M(32)),
        rule(M(32),LYNRA_TRIGGER_HIGH,LYNRA_THRESHOLD_TRIGGER,M(1))
    };
    r[1].actions[0].threshold_input_index=M(32);
    r[1].actions[0].threshold_gate_ms=1000;
    r[1].actions[0].threshold_on=1;
    r[1].actions[0].threshold_off=0;
    start(r,2);
    scan(0,0,0,0);
    scan(10,1,0,BIT(32));
    scan(11,1,0,BIT(32));
    scan(20,0,0,0);
    scan(21,0,0,0);
    scan(30,1,0,BIT(32));
    scan(31,1,0,BIT(32));
    scan(40,0,0,0);
    scan(41,0,0,0);
    scan(1000,0,0,1);
    uint32_t count;
    CHECK(lynra_plc_get_threshold(e,1,0,&count)&&count==2);
    scan(2000,0,0,0);
    finish();puts("PASS threshold source=M, independent gate");
}
static void test_wait_marker(void) {
    LynraRule r[] = {
        rule(1,LYNRA_TRIGGER_RISING,LYNRA_OUTPUT_SET,M(32)),
        rule(M(32),LYNRA_TRIGGER_HIGH,LYNRA_OUTPUT_ON,1)
    };
    r[0].action_count=3;
    r[0].actions[1].type=LYNRA_CMD_WAIT;
    r[0].actions[1].t_ms=100;
    r[0].actions[2].type=LYNRA_OUTPUT_RESET;
    r[0].actions[2].output_index=M(32);
    start(r,2);
    scan(0,1,0,BIT(32));scan(1,0,1,BIT(32));
    scan(100,0,1,0);scan(101,0,0,0);
    finish();puts("PASS SET M -> WAIT -> RESET M");
}
int main(void) {
    test_chain();test_fill();test_timer_capacity();test_parameters();test_invalid();test_rtc_rpn();test_threshold_source();test_wait_marker();
    puts("IQM PASS");return 0;
}
