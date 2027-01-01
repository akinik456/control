#ifndef LYNRA_PLC_ENGINE_H
#define LYNRA_PLC_ENGINE_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "lynra_rtc_conditions.h"
#include "lynra_analog_conditions.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LYNRA_PLC_MAX_INPUTS 32
#define LYNRA_PLC_RTC_INPUT 34 /* RTC binding marker, never a physical input */
#define LYNRA_PLC_ANALOG_INPUT 35 /* Analog comparison binding marker */
#define LYNRA_PLC_STARTUP_INPUT 33 /* One-shot boot event, not a physical input */
#define LYNRA_PLC_MAX_OUTPUTS 32
#define LYNRA_PLC_MAX_MARKERS 32
/* Encoded references: physical I and legacy Q targets keep indices 1..32.
   Source Q: 65..96; M source/target: 97..128. 33/34/35 stay startup/RTC/analog.
   Q/M are sampled from the preceding completed scan, not physical feedback. */
#define LYNRA_PLC_SOURCE_Q(n) (64u + (n))
#define LYNRA_PLC_MARKER(n) (96u + (n))
#define LYNRA_PLC_MAX_RULES 32
#define LYNRA_PLC_MAX_CONDITIONS 4
#define LYNRA_PLC_MAX_ACTIONS 8
#define LYNRA_PLC_MAX_EXPR_TOKENS 16

typedef enum { LYNRA_LOGIC_AND, LYNRA_LOGIC_OR, LYNRA_LOGIC_XOR, LYNRA_LOGIC_AND_EDGE, LYNRA_LOGIC_NAND, LYNRA_LOGIC_NAND_EDGE, LYNRA_LOGIC_NOR, LYNRA_LOGIC_NOT } LynraLogicOperator;
typedef enum { LYNRA_TRIGGER_HIGH, LYNRA_TRIGGER_LOW, LYNRA_TRIGGER_RISING, LYNRA_TRIGGER_FALLING } LynraConditionTrigger;
typedef enum {
 LYNRA_TIMER_ON_OFF_DELAY = 2,
 LYNRA_TIMER_RETENTIVE_ON_DELAY, LYNRA_TIMER_WIPING_RELAY,
 LYNRA_TIMER_EDGE_WIPING_RELAY, LYNRA_TIMER_ASYNC_PULSE,
 LYNRA_TIMER_RANDOM_GENERATOR, LYNRA_TIMER_STAIRWAY,
 LYNRA_TIMER_MULTI_FUNCTION, LYNRA_TIMER_STOPWATCH,
 LYNRA_COUNTER_UP_DOWN,
 LYNRA_COUNTER_HOURS,
 LYNRA_THRESHOLD_TRIGGER,
 LYNRA_CMD_WAIT, LYNRA_CMD_FOLLOW, LYNRA_CMD_SET, LYNRA_CMD_RESET,
  LYNRA_OUTPUT_ON, LYNRA_OUTPUT_OFF, LYNRA_OUTPUT_SET, LYNRA_OUTPUT_RESET, LYNRA_OUTPUT_TOGGLE
} LynraActionType;
typedef enum { LYNRA_RUN_ONCE, LYNRA_RUN_REPEAT } LynraRunPolicy;
typedef enum { LYNRA_EXEC_IDLE, LYNRA_EXEC_RUNNING, LYNRA_EXEC_COMPLETED } LynraExecutionState;
typedef struct { uint8_t input_index; LynraConditionTrigger trigger; } LynraCondition;
/* Optional postfix (RPN) expression. The editor converts parentheses to RPN.
   CONDITION tokens reference conditions[] by zero-based index. */
typedef enum { LYNRA_EXPR_CONDITION, LYNRA_EXPR_AND, LYNRA_EXPR_OR,
               LYNRA_EXPR_XOR, LYNRA_EXPR_NOT } LynraExprOp;
typedef struct { LynraExprOp op; uint8_t condition_index; } LynraExprToken;
typedef struct {
 LynraActionType type;
 uint8_t output_index;
 uint8_t follow_input_index; /* FOLLOW: encoded I/Q/M source; WAIT: unused */
 uint32_t t_ms, th_ms, tl_ms;
 uint32_t warning_before_ms, warning_off_ms;
 uint8_t n;
  uint8_t th_random; /* 0=fixed, 1=random 0..TH */
  uint8_t tl_random; /* 0=fixed, 1=random 0..TL */
 uint8_t stopwatch_time_base; /* 0=ms, 1=seconds, 2=minutes */
 uint8_t reset_input_index; /* Retentive timer R input; 0 = no external reset */
 uint8_t repeat; /* 0=single cycle, 1=repeat until RESET */
 uint8_t retrigger; /* 0=ignore new trigger, 1=restart from beginning */
 uint8_t counter_input_index;   /* Cnt */
 uint8_t direction_input_index; /* Dir: 0=UP, 1=DOWN */
 int32_t counter_start_value;
 int32_t counter_on;
 int32_t counter_off;
 uint8_t hours_enable_input_index;  /* EN */
 uint8_t hours_reset_all_input_index; /* Ral */
 uint64_t hours_target_ms;          /* Target */
 uint8_t threshold_input_index;   /* Fre */
 uint32_t threshold_gate_ms;      /* G_T: 0-100000 ms */
 uint32_t threshold_on;           /* On: pulse count */
 uint32_t threshold_off;          /* Off: pulse count */
 uint8_t virtual_start; /* Timer functions including stopwatch */
} LynraAction;
typedef struct {
 uint32_t id;
 LynraLogicOperator logic_operator;
 LynraRunPolicy run_policy;
 uint8_t condition_count;
 LynraCondition conditions[LYNRA_PLC_MAX_CONDITIONS];
 uint8_t expression_count; /* 0 = legacy logic_operator */
 LynraExprToken expression[LYNRA_PLC_MAX_EXPR_TOKENS];
 uint8_t action_count;
 LynraAction actions[LYNRA_PLC_MAX_ACTIONS];
} LynraRule;
/* RTC configuration is separate to preserve the existing rule/condition ABI.
   Each marker in rules[] must have exactly one binding; indices are zero-based. */
typedef enum {
 LYNRA_RTC_WEEKLY = 0, LYNRA_RTC_CALENDAR = 1, LYNRA_RTC_ASTRONOMICAL = 2
} LynraRtcConditionType;
typedef struct {
 uint8_t rule_index, condition_index;
 LynraRtcConditionType type;
 union {
  LynraRtcWeekly weekly;
  LynraRtcCalendar calendar;
  LynraRtcAstronomical astronomical;
 } config;
} LynraRtcBinding;
/* Ortak API alan kimlikleri */
typedef enum {
    LYNRA_FIELD_INPUT,
    LYNRA_FIELD_OUTPUT,
    LYNRA_FIELD_TRIGGER_MODE,

    LYNRA_FIELD_TON_MS,
    LYNRA_FIELD_TOFF_MS,

    LYNRA_FIELD_TRIGGER_COUNT,
    LYNRA_FIELD_COMPLETION_COUNT,

    LYNRA_FIELD_COUNTER_VALUE,
    LYNRA_FIELD_COUNTER_PRESET,

    LYNRA_FIELD_ELAPSED_MS,
    LYNRA_FIELD_TH_MS,
    LYNRA_FIELD_TL_MS,
    LYNRA_FIELD_WARNING_BEFORE_MS,
    LYNRA_FIELD_WARNING_OFF_MS,
    LYNRA_FIELD_PULSE_COUNT,
    LYNRA_FIELD_STOPWATCH_TIME_BASE,
    LYNRA_FIELD_RESET_INPUT_INDEX,
    LYNRA_FIELD_REPEAT,
    LYNRA_FIELD_RETRIGGER,
    LYNRA_FIELD_COUNTER_INPUT_INDEX,
    LYNRA_FIELD_DIRECTION_INPUT_INDEX,
    LYNRA_FIELD_COUNTER_START_VALUE,
    LYNRA_FIELD_COUNTER_ON,
    LYNRA_FIELD_COUNTER_OFF,
    LYNRA_FIELD_HOURS_ENABLE_INPUT_INDEX,
    LYNRA_FIELD_HOURS_RESET_ALL_INPUT_INDEX,
    LYNRA_FIELD_HOURS_TARGET_MS,
    LYNRA_FIELD_THRESHOLD_INPUT_INDEX,
    LYNRA_FIELD_THRESHOLD_GATE_MS,
    LYNRA_FIELD_THRESHOLD_ON,
    LYNRA_FIELD_THRESHOLD_OFF,
    LYNRA_FIELD_EXECUTION_STATE,
    LYNRA_FIELD_HOURS_ELAPSED_MS,
    LYNRA_FIELD_HOURS_TOTAL_MS,
    LYNRA_FIELD_THRESHOLD_LAST_COUNT,
    LYNRA_FIELD_OUTPUT_STATE,
    LYNRA_FIELD_REMAINING_MS,
    LYNRA_FIELD_RANDOM_PENDING,
    LYNRA_FIELD_MULTI_PERMANENT,
    LYNRA_FIELD_COUNTER_DIRECTION,
     LYNRA_FIELD_TH_RANDOM,
     LYNRA_FIELD_TL_RANDOM,
     LYNRA_FIELD_VIRTUAL_START
} LynraFieldId;

/* Ortak API değer tipi */
typedef int64_t LynraFieldValue;
#define LYNRA_MAX_PARAMETERS 32

typedef struct {
    LynraFieldId id;
    LynraFieldValue value;
} LynraParameter;
typedef struct {
    size_t count;
    LynraParameter items[LYNRA_MAX_PARAMETERS];
} LynraValues;
typedef struct {
    size_t count;
    LynraParameter items[LYNRA_MAX_PARAMETERS];
} LynraParameters;
typedef struct LynraPlcEngine LynraPlcEngine;
/* Synchronous callback: copy event immediately; never block or reenter engine.
   Register/unregister under the same lock used for scan. Indices are zero-based. */
typedef enum {
    LYNRA_EVENT_WAIT_START = 1,
    LYNRA_EVENT_WAIT_DONE,
    LYNRA_EVENT_COUNTER_CHANGED,
    LYNRA_EVENT_TIMER_START,
    LYNRA_EVENT_TIMER_RETRIGGER,
    LYNRA_EVENT_TIMER_DONE,
    LYNRA_EVENT_TIMER_CANCEL,
    LYNRA_EVENT_TIMER_RESET,
    LYNRA_EVENT_TIMER_PHASE,
    LYNRA_EVENT_TIMER_PAUSE,
    LYNRA_EVENT_TIMER_RESUME,
    LYNRA_EVENT_TIMER_PERMANENT,
    LYNRA_EVENT_THRESHOLD_CHANGED,
    LYNRA_EVENT_THRESHOLD_INVALID,
    LYNRA_EVENT_WAIT_CANCEL
} LynraEventType;
typedef struct {
    uint64_t time_ms;
    int64_t value;
    uint8_t rule_index, action_index;
    LynraEventType type;
} LynraEvent;
typedef void (*LynraEventCallback)(void *context, const LynraEvent *event);
void lynra_plc_set_event_callback(LynraPlcEngine *engine, LynraEventCallback callback, void *context);
LynraPlcEngine *lynra_plc_create(void);
void lynra_plc_destroy(LynraPlcEngine *engine);
void lynra_plc_reset(LynraPlcEngine *engine);
/* Call once after successful boot program load and RUN. */
bool lynra_plc_signal_startup(LynraPlcEngine *engine);
bool lynra_plc_load_rules(LynraPlcEngine *engine, const LynraRule *rules, size_t count);
bool lynra_plc_scan(LynraPlcEngine *engine, uint64_t now_ms, uint32_t inputs);
/* Copies rules and bindings atomically. RTC markers accept HIGH/LOW only.
   RTC rules cannot use legacy AND_EDGE/NAND_EDGE, counters or virtual startup. */
bool lynra_plc_load_rules_rtc(LynraPlcEngine *engine, const LynraRule *rules,
    size_t count, const LynraRtcBinding *bindings, size_t binding_count);
/* now_ms remains monotonic; rtc is independent local civil time.
   NULL/invalid RTC inhibits affected rules only. Location is needed only
   for astronomical solar endpoints; solar calculations are cached by date.
   Invalid RTC rules cancel their actions and force their target outputs OFF,
   even if another rule also targets those outputs. Legacy scan supplies no RTC. */
bool lynra_plc_scan_rtc(LynraPlcEngine *engine, uint64_t now_ms, uint32_t inputs,
    const LynraRtcNow *rtc, const LynraRtcLocation *location);
/* Extended load/scan preserve legacy ABI. Analog marker requires HIGH and
   exactly one binding. Invalid/missing samples inhibit the affected rule
   and force its targets OFF (including any shared Q/M targets). No analog
   conditions are treated as digital inputs. */
/* Side-effect-free preflight; no temporary engine or allocation. */
bool lynra_plc_validate_rules_rtc(const LynraRule *rules, size_t count,
    const LynraRtcBinding *bindings, size_t binding_count);
bool lynra_plc_validate_rules_ex(const LynraRule *rules, size_t count,
    const LynraRtcBinding *rtc_bindings, size_t rtc_count,
    const LynraAnalogBinding *analog_bindings, size_t analog_count);
bool lynra_plc_load_rules_ex(LynraPlcEngine *engine, const LynraRule *rules,
    size_t count, const LynraRtcBinding *rtc_bindings, size_t rtc_count,
    const LynraAnalogBinding *analog_bindings, size_t analog_count);
bool lynra_plc_scan_ex(LynraPlcEngine *engine, uint64_t now_ms, uint32_t inputs,
    const LynraRtcNow *rtc, const LynraRtcLocation *location,
    const LynraAnalogFrame *analog);
uint32_t lynra_plc_get_analog_fault_mask(const LynraPlcEngine *engine);
/* Bit n: zero-based RTC rule n inhibited in the last scan. */
uint32_t lynra_plc_get_rtc_fault_mask(const LynraPlcEngine *engine);
size_t lynra_plc_get_rule_count(const LynraPlcEngine *engine);
bool lynra_plc_get_action_info(
    const LynraPlcEngine *engine,
    size_t rule_index,
    size_t action_index,
    LynraActionType *type,
    size_t *action_count);
uint32_t lynra_plc_get_inputs(const LynraPlcEngine *engine);
uint32_t lynra_plc_get_outputs(const LynraPlcEngine *engine);
/* Logical M1..M32, never included in physical outputs. Reset clears all M. */
uint32_t lynra_plc_get_markers(const LynraPlcEngine *engine);
bool lynra_plc_get_action_state(const LynraPlcEngine *engine, size_t rule_index,
                                size_t action_index, LynraExecutionState *state);
bool lynra_plc_get_rule_state(const LynraPlcEngine *engine, size_t rule_index,
                              LynraExecutionState *state);
bool lynra_plc_get_stopwatch(const LynraPlcEngine *engine, size_t rule_index,
                            size_t action_index, uint64_t *value);
bool lynra_plc_get_counter(
    const LynraPlcEngine *engine,
    size_t rule_index,
    size_t action_index,
    int32_t *value);
bool lynra_plc_get_hours(
    const LynraPlcEngine *engine,
    size_t rule_index,
    size_t action_index,
    uint64_t *elapsed_ms,
    uint64_t *total_ms);
bool lynra_plc_get_threshold(
    const LynraPlcEngine *engine,
    size_t rule_index,
    size_t action_index,
    uint32_t *pulse_count);
bool lynra_plc_get_on_delay_counters(
    const LynraPlcEngine *engine,
    size_t rule_index,
    size_t action_index,
    uint32_t *trigger_count,
    uint32_t *completion_count);
bool lynra_plc_get_parameters(
    const LynraPlcEngine *engine,
    size_t rule_index,
    size_t action_index,
    LynraParameters *parameters);
bool lynra_plc_get_values(
    const LynraPlcEngine *engine,
    size_t rule_index,
    size_t action_index,
    LynraValues *values);		
bool lynra_plc_set_parameter(
    LynraPlcEngine *engine,
    size_t rule_index,
    size_t action_index,
    LynraFieldId parameter,
    LynraFieldValue value);
bool lynra_plc_get_field(
    const LynraPlcEngine *engine,
    size_t rule_index,
    size_t action_index,
    LynraFieldId field,
    LynraFieldValue *value);	
bool lynra_plc_set_field(
    LynraPlcEngine *engine,
    size_t rule_index,
    size_t action_index,
    LynraFieldId field,
    LynraFieldValue value);		
		
#ifdef __cplusplus
}
#endif
#endif
