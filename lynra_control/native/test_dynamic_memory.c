#include "lynra_PLC_engine.h"
#include <stdio.h>
#include <stdlib.h>
static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); ++failures; } } while(0)
static LynraRule rules[LYNRA_PLC_MAX_RULES];
static void prepare(size_t n, unsigned actions) {
 for(size_t i=0;i<n;i++) {
  rules[i]=(LynraRule){0}; rules[i].id=(uint32_t)i+1;
  rules[i].condition_count=1; rules[i].conditions[0].input_index=1;
  rules[i].conditions[0].trigger=LYNRA_TRIGGER_HIGH;
  rules[i].action_count=(uint8_t)(1+i%actions);
  for(unsigned j=0;j<rules[i].action_count;j++) {
   rules[i].actions[j].type=LYNRA_TIMER_ON_OFF_DELAY;
   rules[i].actions[j].output_index=j+1;
   rules[i].actions[j].th_ms=10;
  }
 }
}
int main(void) {
 for(unsigned cycle=0;cycle<100;cycle++) {
  LynraPlcEngine *e=lynra_plc_create(); if(!e) return 1;
  CHECK(lynra_plc_create()==NULL);
  const size_t sizes[]={1,64,3,0,32,1};
  for(unsigned k=0;k<sizeof sizes/sizeof sizes[0];k++) {
   size_t n=sizes[k]; prepare(n,16);
   if(n==64) for(size_t i=0;i<n;i++) { rules[i]=rules[15]; rules[i].id=(uint32_t)i+1; }
   CHECK(lynra_plc_load_rules(e,n?rules:NULL,n));
   CHECK(lynra_plc_get_rule_count(e)==n);
   CHECK(lynra_plc_scan(e,0,1)); CHECK(lynra_plc_scan(e,10,1));
   CHECK(lynra_plc_get_outputs(e)==(n==64?65535u:n>=16?65535u:n?((1u<<n)-1):0));
   if(n) {
    LynraActionType type; size_t count;
    CHECK(lynra_plc_get_action_info(e,n-1,rules[n-1].action_count-1,&type,&count));
    CHECK(!lynra_plc_get_action_info(e,n,0,&type,&count));
    CHECK(!lynra_plc_get_action_info(e,n-1,rules[n-1].action_count,&type,&count));
    LynraRule invalid=rules[0]; invalid.action_count=0;
    CHECK(!lynra_plc_load_rules(e,&invalid,1));
    CHECK(lynra_plc_get_rule_count(e)==n);
    CHECK(lynra_plc_scan(e,11,1)); CHECK(lynra_plc_get_outputs(e)!=0);
   }
   lynra_plc_reset(e); CHECK(lynra_plc_get_outputs(e)==0);
  }
  lynra_plc_destroy(e);
 }
 printf("100 cycles, 600 program loads; failures=%d\n",failures);
 return failures?EXIT_FAILURE:EXIT_SUCCESS;
}
