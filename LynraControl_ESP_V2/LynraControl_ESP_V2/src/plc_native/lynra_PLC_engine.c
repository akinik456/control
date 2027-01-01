#include "lynra_PLC_engine.h"
#include <string.h>
#include <stdlib.h>
#ifdef ESP_PLATFORM
#include <stdio.h>
#include "esp_heap_caps.h"
static void load_diag(const char *stage, size_t bytes) {
    printf("[PLC MEM] %s bytes=%u free=%u largest=%u\n", stage, (unsigned)bytes,
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}
#else
#define load_diag(stage, bytes) ((void)0)
#endif



typedef struct { 
bool event_phase;
bool started; 
bool prev_match; 
bool output_on; 
uint32_t trigger_count;
uint32_t completion_count;
uint64_t started_at; 
uint64_t elapsed_ms; 
uint32_t pulse_phase;
 uint32_t edge_phase_delay_ms;
 uint32_t transition_delay_ms; 
uint64_t random_due_ms; 
bool random_pending; 
bool random_target; 
bool multi_permanent; 
bool multi_cancel_press; 
bool stairway_suppress_release; 
int32_t counter_value;
bool counter_prev_cnt;
uint64_t hours_elapsed_ms;       /* Güncel çalışma süresi */
uint64_t hours_total_ms;         /* Kümülatif çalışma süresi */
uint64_t hours_last_update_ms;   /* Son güncelleme zamanı */LynraExecutionState execution_state; 
uint32_t threshold_count;
uint32_t threshold_last_count;
uint64_t threshold_window_start_ms;
bool threshold_prev_input;
 bool virtual_started;
 bool physical_taken_over;
} TimerState;
typedef struct {
 bool occupied;
 LynraRtcDate date;
 LynraRtcResult result;
 LynraRtcSolarTimes times;
} SolarCacheEntry;

struct LynraPlcEngine {
 LynraEventCallback event_callback;
 void *event_context;
 bool in_use, has_last_scan;
 bool startup_issued, startup_pending;
 uint64_t last_scan;
 uint64_t outputs, previous_sample_outputs;
 uint32_t previous_inputs, random_state;
 size_t count;
 LynraRule *rules;
 LynraRtcBinding *rtc_bindings;
 uint8_t rtc_index[LYNRA_PLC_MAX_RULES][LYNRA_PLC_MAX_CONDITIONS];
 uint32_t rtc_rule_mask, rtc_fault_mask;
 LynraAnalogBinding *analog_bindings;
 uint8_t analog_index[LYNRA_PLC_MAX_RULES][LYNRA_PLC_MAX_CONDITIONS];
 uint8_t analog_latch[LYNRA_PLC_MAX_RULES]; /* one bit per condition */
 uint32_t analog_rule_mask, analog_fault_mask;
 LynraRtcLocation solar_location;
 SolarCacheEntry solar_cache[5];
 unsigned solar_next;
 bool rule_prev_active[LYNRA_PLC_MAX_RULES];
  uint8_t cmd_pc[LYNRA_PLC_MAX_RULES];
  bool cmd_running[LYNRA_PLC_MAX_RULES];
  bool cmd_waiting[LYNRA_PLC_MAX_RULES];
  uint64_t cmd_wait_at[LYNRA_PLC_MAX_RULES];
  uint64_t cmd_latch_mask[LYNRA_PLC_MAX_RULES];
  uint64_t cmd_latch_values[LYNRA_PLC_MAX_RULES];
  uint64_t cmd_follow_mask[LYNRA_PLC_MAX_RULES];
 uint64_t output_control_mask;
 uint64_t output_control_values;
 TimerState *timers[LYNRA_PLC_MAX_RULES];
 TimerState *timer_storage;
 size_t timer_count;
};
/* Source and target IDs occupy distinct namespaces. Never shift by an encoded ID. */
static bool valid_source(unsigned id) {
 return (id >= 1 && id <= LYNRA_PLC_MAX_INPUTS) ||
        (id >= LYNRA_PLC_SOURCE_Q(1) && id <= LYNRA_PLC_SOURCE_Q(32)) ||
        (id >= LYNRA_PLC_MARKER(1) && id <= LYNRA_PLC_MARKER(32));
}
static bool optional_source(unsigned id) { return id == 0 || valid_source(id); }
static bool valid_target(unsigned id) {
 return (id >= 1 && id <= LYNRA_PLC_MAX_OUTPUTS) ||
        (id >= LYNRA_PLC_MARKER(1) && id <= LYNRA_PLC_MARKER(32));
}
static uint64_t target_mask(unsigned id) {
 if (id >= 1 && id <= LYNRA_PLC_MAX_OUTPUTS) return UINT64_C(1) << (id - 1);
 if (id >= LYNRA_PLC_MARKER(1) && id <= LYNRA_PLC_MARKER(32))
  return UINT64_C(1) << (32 + id - LYNRA_PLC_MARKER(1));
 return 0;
}
static bool source_level(uint32_t inputs, uint64_t outputs, unsigned id) {
 if (id >= 1 && id <= LYNRA_PLC_MAX_INPUTS)
  return (inputs & (UINT32_C(1) << (id - 1))) != 0;
 if (id >= LYNRA_PLC_SOURCE_Q(1) && id <= LYNRA_PLC_SOURCE_Q(32))
  return (outputs & target_mask(id - 64)) != 0;
 if (id >= LYNRA_PLC_MARKER(1) && id <= LYNRA_PLC_MARKER(32))
  return (outputs & target_mask(id)) != 0;
 return false;
}

/* One engine instance; program storage is allocated only on load. */
static LynraPlcEngine instance;
LynraPlcEngine *lynra_plc_create(void) {
 if (instance.in_use) return NULL;
 memset(&instance, 0, sizeof(instance));
 instance.in_use = true;
 return &instance;
}
void lynra_plc_destroy(LynraPlcEngine *e) {
 if (e != &instance || !e->in_use) return;
 free(e->rules);
 free(e->rtc_bindings);
 free(e->analog_bindings);
 free(e->timer_storage);
 memset(e, 0, sizeof(*e));
}
void lynra_plc_set_event_callback(LynraPlcEngine *e, LynraEventCallback callback, void *context) {
 if (!e || !e->in_use) return;
 e->event_callback = callback;
 e->event_context = context;
}
static void emit_event(LynraPlcEngine *e, uint64_t now, size_t r, unsigned a, LynraEventType type, int64_t value) {
 if (!e->event_callback) return;
 const LynraEvent event = {now, value, (uint8_t)r, (uint8_t)a, type};
 e->event_callback(e->event_context, &event);
}
void lynra_plc_reset(LynraPlcEngine *e) {
 if (!e || !e->in_use) return;
 e->startup_pending = false;
 e->rtc_fault_mask = 0;
 e->analog_fault_mask = 0;
 memset(e->analog_latch, 0, sizeof(e->analog_latch));
 memset(e->solar_cache, 0, sizeof(e->solar_cache));
 e->solar_next = 0;
 if (e->timer_count)
  memset(e->timer_storage, 0, e->timer_count * sizeof(TimerState));
 for (size_t i = 0; i < e->count; ++i) {
    for (unsigned j = 0; j < e->rules[i].action_count; ++j) {
        const LynraAction *a = &e->rules[i].actions[j];

        if (a->type == LYNRA_COUNTER_UP_DOWN) {
            e->timers[i][j].counter_value =
                a->counter_start_value;
        }
    }
}
 memset(e->rule_prev_active, 0, sizeof(e->rule_prev_active));
 memset(e->cmd_pc, 0, sizeof(e->cmd_pc));
 memset(e->cmd_running, 0, sizeof(e->cmd_running));
 memset(e->cmd_waiting, 0, sizeof(e->cmd_waiting));
 memset(e->cmd_wait_at, 0, sizeof(e->cmd_wait_at));
 memset(e->cmd_latch_mask, 0, sizeof(e->cmd_latch_mask));
 memset(e->cmd_latch_values, 0, sizeof(e->cmd_latch_values));
 memset(e->cmd_follow_mask, 0, sizeof(e->cmd_follow_mask));
 e->output_control_mask = 0;
 e->output_control_values = 0;
 e->outputs = 0; e->previous_sample_outputs = 0; e->previous_inputs = 0; e->random_state = 0x9E3779B9u; e->last_scan = 0; e->has_last_scan = false;
}
bool lynra_plc_signal_startup(LynraPlcEngine *e) {
 if (!e || !e->in_use || !e->count || e->startup_issued) return false;
 e->startup_issued = true;
 e->startup_pending = true;
 return true;
}
/* WAIT may appear anywhere in a modern output sequence. */
static bool output_sequence(const LynraRule *r) {
 bool wait = false, modern = false, legacy = false;
 for (unsigned j = 0; j < r->action_count; ++j) {
  LynraActionType t = r->actions[j].type;
  wait |= t == LYNRA_CMD_WAIT;
  modern |= t >= LYNRA_OUTPUT_ON;
  legacy |= t >= LYNRA_CMD_FOLLOW && t <= LYNRA_CMD_RESET;
 }
 return modern || (wait && !legacy);
}
static bool has_wait(const LynraRule *r) {
 for (unsigned j = 0; j < r->action_count; ++j)
  if (r->actions[j].type == LYNRA_CMD_WAIT) return true;
 return false;
}
static LynraRtcResult eval_rtc(const LynraRtcBinding *b, const LynraRtcNow *now,
    LynraRtcSolarProvider solar, void *ctx) {
 switch (b->type) {
  case LYNRA_RTC_WEEKLY: return lynra_rtc_weekly(&b->config.weekly, now);
  case LYNRA_RTC_CALENDAR: return lynra_rtc_calendar(&b->config.calendar, now);
  case LYNRA_RTC_ASTRONOMICAL: return lynra_rtc_astronomical(&b->config.astronomical, now, solar, ctx);
  default: return LYNRA_RTC_BAD_CONFIG;
 }
}
bool lynra_plc_load_rules(LynraPlcEngine *e, const LynraRule *rules, size_t count) {
 return lynra_plc_load_rules_rtc(e, rules, count, NULL, 0);
}
bool lynra_plc_load_rules_rtc(LynraPlcEngine *e, const LynraRule *rules, size_t count,
    const LynraRtcBinding *bindings, size_t binding_count) {
 return lynra_plc_load_rules_ex(e, rules, count, bindings, binding_count, NULL, 0);
}
static bool validate_rules_ex(const LynraRule *rules, size_t count,
    const LynraRtcBinding *bindings, size_t binding_count,
    const LynraAnalogBinding *analog_bindings, size_t analog_count,
    uint8_t rtc_index[LYNRA_PLC_MAX_RULES][LYNRA_PLC_MAX_CONDITIONS],
    uint32_t *out_rtc_mask,
    uint8_t analog_index[LYNRA_PLC_MAX_RULES][LYNRA_PLC_MAX_CONDITIONS],
    uint32_t *out_analog_mask) {
 if (count > LYNRA_PLC_MAX_RULES || (count && !rules)) return false;
 if (analog_count > count * LYNRA_PLC_MAX_CONDITIONS || (analog_count && !analog_bindings)) return false;
 memset(analog_index, 0, LYNRA_PLC_MAX_RULES * LYNRA_PLC_MAX_CONDITIONS);
 uint32_t analog_rule_mask = 0;
 for (size_t k = 0; k < analog_count; ++k) {
  const LynraAnalogBinding *b = &analog_bindings[k];
  if (!lynra_analog_binding_valid(b) || b->rule_index >= count ||
      b->condition_index >= LYNRA_PLC_MAX_CONDITIONS ||
      b->condition_index >= rules[b->rule_index].condition_count ||
      rules[b->rule_index].conditions[b->condition_index].input_index != LYNRA_PLC_ANALOG_INPUT ||
      analog_index[b->rule_index][b->condition_index]) return false;
  analog_index[b->rule_index][b->condition_index] = (uint8_t)(k+1);
  analog_rule_mask |= UINT32_C(1) << b->rule_index;
 }
 if (binding_count > count * LYNRA_PLC_MAX_CONDITIONS ||
     (binding_count && !bindings)) return false;
 memset(rtc_index, 0, LYNRA_PLC_MAX_RULES * LYNRA_PLC_MAX_CONDITIONS);
 uint32_t rtc_rule_mask = 0;
 for (size_t k = 0; k < binding_count; ++k) {
  const LynraRtcBinding *b = &bindings[k];
  if (b->rule_index >= count || b->condition_index >= LYNRA_PLC_MAX_CONDITIONS ||
      b->condition_index >= rules[b->rule_index].condition_count ||
      rules[b->rule_index].conditions[b->condition_index].input_index != LYNRA_PLC_RTC_INPUT ||
      rtc_index[b->rule_index][b->condition_index] ||
      eval_rtc(b, NULL, NULL, NULL) != LYNRA_RTC_UNKNOWN) return false;
  rtc_index[b->rule_index][b->condition_index] = (uint8_t)(k + 1);
  rtc_rule_mask |= UINT32_C(1) << b->rule_index;
 }
 for (size_t i = 0; i < count; ++i) {
  const LynraRule *r = &rules[i];
  if (r->run_policy > LYNRA_RUN_REPEAT ||
      !r->condition_count || r->condition_count > LYNRA_PLC_MAX_CONDITIONS ||
      !r->action_count || r->action_count > LYNRA_PLC_MAX_ACTIONS ||
      r->logic_operator > LYNRA_LOGIC_NOT) return false;
  /* Validate RPN stack shape before accepting a program. */
  if (r->expression_count > LYNRA_PLC_MAX_EXPR_TOKENS) return false;
  if (r->expression_count) {
   unsigned depth = 0;
   for (unsigned t = 0; t < r->expression_count; ++t) {
    const LynraExprToken *x = &r->expression[t];
    if (x->op == LYNRA_EXPR_CONDITION) {
     if (x->condition_index >= r->condition_count ||
         depth >= LYNRA_PLC_MAX_EXPR_TOKENS) return false;
     ++depth;
    } else if (x->op == LYNRA_EXPR_NOT) {
     if (depth < 1) return false;
    } else if (x->op == LYNRA_EXPR_AND || x->op == LYNRA_EXPR_OR ||
               x->op == LYNRA_EXPR_XOR) {
     if (depth < 2) return false;
     --depth;
    } else return false;
   }
   if (depth != 1) return false;
  }
  for (unsigned c = 0; c < r->condition_count; ++c) {
   if (r->conditions[c].input_index == LYNRA_PLC_ANALOG_INPUT) {
    if (!analog_index[i][c] || r->conditions[c].trigger != LYNRA_TRIGGER_HIGH ||
        (!r->expression_count && (r->logic_operator == LYNRA_LOGIC_AND_EDGE ||
                                  r->logic_operator == LYNRA_LOGIC_NAND_EDGE))) return false;
    continue;
   }
   if (r->conditions[c].input_index == LYNRA_PLC_RTC_INPUT) {
    if (!rtc_index[i][c] ||
        (r->conditions[c].trigger != LYNRA_TRIGGER_HIGH &&
         r->conditions[c].trigger != LYNRA_TRIGGER_LOW) ||
        (!r->expression_count && (r->logic_operator == LYNRA_LOGIC_AND_EDGE ||
                                 r->logic_operator == LYNRA_LOGIC_NAND_EDGE))) return false;
    continue;
   }
   if (r->conditions[c].input_index == LYNRA_PLC_STARTUP_INPUT) {
    /* Startup is a standalone event, not a level or a logical expression. */
    if (r->condition_count != 1 || r->conditions[c].trigger != LYNRA_TRIGGER_RISING ||
        r->logic_operator != LYNRA_LOGIC_AND || r->expression_count > 1) return false;
    for (unsigned a = 0; a < r->action_count; ++a) {
     LynraActionType t = r->actions[a].type;
     if (t != LYNRA_CMD_WAIT && (t < LYNRA_OUTPUT_ON || t > LYNRA_OUTPUT_TOGGLE)) return false;
    }
    continue;
   }
   if (!valid_source(r->conditions[c].input_index) ||
       r->conditions[c].trigger > LYNRA_TRIGGER_FALLING) return false;
  }
   /* Command sequences cannot mix with predefined function blocks. */
   bool output_controls = output_sequence(r);
   bool commands = !output_controls && r->actions[0].type >= LYNRA_CMD_WAIT;
   uint64_t used_outputs = 0;
   for (unsigned a = 0; a < r->action_count; ++a) {
       const LynraAction *act = &r->actions[a];
       if (((rtc_rule_mask | analog_rule_mask) & (UINT32_C(1) << i)) &&
           (act->virtual_start || act->type == LYNRA_COUNTER_UP_DOWN ||
            act->type == LYNRA_COUNTER_HOURS || act->type == LYNRA_THRESHOLD_TRIGGER)) return false;
       if (output_controls) {
           if (act->type == LYNRA_CMD_WAIT) {
               if (act->output_index != 0) return false;
               continue;
           }
           if (act->type < LYNRA_OUTPUT_ON || act->type > LYNRA_OUTPUT_TOGGLE ||
               !valid_target(act->output_index)) return false;
           continue;
       }
       if ((act->type >= LYNRA_CMD_WAIT) != commands) return false;
       if (commands) {
           if (act->type > LYNRA_CMD_RESET) return false;
           if (act->type == LYNRA_CMD_WAIT) {
               if (act->output_index != 0) return false;
           } else {
               if (!valid_target(act->output_index)) return false;
               uint64_t bit = target_mask(act->output_index);
               if (used_outputs & bit) return false;
               used_outputs |= bit;
               if (act->type == LYNRA_CMD_FOLLOW &&
                   (!valid_source(act->follow_input_index))) return false;
           }
       }
   }
   if (commands || output_controls) continue;
   for (unsigned a = 0; a < r->action_count; ++a)
    if ((r->actions[a].type != LYNRA_TIMER_ON_OFF_DELAY &&
        r->actions[a].type != LYNRA_TIMER_WIPING_RELAY &&
        r->actions[a].type != LYNRA_TIMER_EDGE_WIPING_RELAY &&
        r->actions[a].type != LYNRA_TIMER_ASYNC_PULSE &&
        r->actions[a].type != LYNRA_TIMER_RANDOM_GENERATOR &&
        r->actions[a].type != LYNRA_TIMER_STAIRWAY &&
        r->actions[a].type != LYNRA_TIMER_MULTI_FUNCTION &&
        r->actions[a].type != LYNRA_TIMER_STOPWATCH &&
				r->actions[a].type != LYNRA_COUNTER_UP_DOWN &&
				r->actions[a].type != LYNRA_COUNTER_HOURS &&
				r->actions[a].type != LYNRA_THRESHOLD_TRIGGER) ||
        !valid_target(r->actions[a].output_index) ||
        !optional_source(r->actions[a].reset_input_index) ||
			  !optional_source(r->actions[a].direction_input_index) ||
        !optional_source(r->actions[a].hours_enable_input_index) ||
        !optional_source(r->actions[a].hours_reset_all_input_index) ||
				(r->actions[a].type == LYNRA_COUNTER_UP_DOWN &&
				!valid_source(r->actions[a].counter_input_index)) ||
				(r->actions[a].type == LYNRA_THRESHOLD_TRIGGER &&
			  (!valid_source(r->actions[a].threshold_input_index) ||
				r->actions[a].threshold_gate_ms < 1000 ||
				r->actions[a].threshold_gate_ms > 100000 ||
				r->actions[a].threshold_on > 9999 ||
				r->actions[a].threshold_off > 9999)) ||
			 r->actions[a].virtual_start > 1 ||
             (r->actions[a].virtual_start &&
              ((r->actions[a].type > LYNRA_TIMER_RANDOM_GENERATOR &&
               r->actions[a].type != LYNRA_TIMER_STOPWATCH))) ||
             r->actions[a].repeat > 1 ||
             (r->actions[a].type == LYNRA_TIMER_ON_OFF_DELAY &&
              r->actions[a].repeat && r->actions[a].tl_ms == 0) ||
			 r->actions[a].retrigger > 1 ||
       (r->actions[a].type == LYNRA_TIMER_STOPWATCH &&
        r->actions[a].stopwatch_time_base > 2) ||
       (r->actions[a].type == LYNRA_TIMER_STAIRWAY &&
        (r->actions[a].t_ms == 0 ||
         r->actions[a].warning_before_ms > r->actions[a].t_ms ||
         r->actions[a].warning_off_ms > r->actions[a].warning_before_ms)) ||
       (r->actions[a].type == LYNRA_TIMER_MULTI_FUNCTION &&
        (r->actions[a].t_ms == 0 || r->actions[a].tl_ms == 0 ||
         r->actions[a].warning_before_ms > r->actions[a].t_ms ||
         r->actions[a].warning_off_ms > r->actions[a].warning_before_ms)) ||
       (r->actions[a].type == LYNRA_TIMER_EDGE_WIPING_RELAY &&
        (r->actions[a].th_ms == 0 ||
				 r->actions[a].tl_ms == 0)) ||
       (r->actions[a].type == LYNRA_TIMER_ASYNC_PULSE &&
        (r->actions[a].th_ms == 0 || r->actions[a].tl_ms == 0))) return false;
 }
 *out_rtc_mask = rtc_rule_mask;
 *out_analog_mask = analog_rule_mask;
 return true;
}
bool lynra_plc_validate_rules_ex(const LynraRule *rules, size_t count,
    const LynraRtcBinding *bindings, size_t binding_count,
    const LynraAnalogBinding *analog_bindings, size_t analog_count) {
 uint8_t rtc_index[LYNRA_PLC_MAX_RULES][LYNRA_PLC_MAX_CONDITIONS];
 uint8_t analog_index[LYNRA_PLC_MAX_RULES][LYNRA_PLC_MAX_CONDITIONS];
 uint32_t rtc_mask, analog_mask;
 return validate_rules_ex(rules, count, bindings, binding_count, analog_bindings, analog_count,
                          rtc_index, &rtc_mask, analog_index, &analog_mask);
}
bool lynra_plc_validate_rules_rtc(const LynraRule *rules, size_t count,
    const LynraRtcBinding *bindings, size_t binding_count) {
 return lynra_plc_validate_rules_ex(rules, count, bindings, binding_count, NULL, 0);
}
bool lynra_plc_load_rules_ex(LynraPlcEngine *e, const LynraRule *rules, size_t count,
    const LynraRtcBinding *bindings, size_t binding_count,
    const LynraAnalogBinding *analog_bindings, size_t analog_count) {
 uint8_t rtc_index[LYNRA_PLC_MAX_RULES][LYNRA_PLC_MAX_CONDITIONS];
 uint8_t analog_index[LYNRA_PLC_MAX_RULES][LYNRA_PLC_MAX_CONDITIONS];
 uint32_t rtc_rule_mask, analog_rule_mask;
 if (!e || !e->in_use ||
     !validate_rules_ex(rules, count, bindings, binding_count, analog_bindings, analog_count,
                        rtc_index, &rtc_rule_mask, analog_index, &analog_rule_mask)) return false;
 /* Allocate before replacing the old program: failure leaves it intact. */
 size_t timer_count = 0;
 for (size_t i = 0; i < count; ++i) timer_count += rules[i].action_count;
#ifdef ESP_PLATFORM
 printf("[PLC MEM] rule=%u action=%u timer=%u old_rules=%u old_timers=%u new_rules=%u new_timers=%u\n",
        (unsigned)sizeof(LynraRule), (unsigned)sizeof(LynraAction), (unsigned)sizeof(TimerState),
        (unsigned)e->count, (unsigned)e->timer_count, (unsigned)count, (unsigned)timer_count);
#endif
 load_diag("RULE ALLOC BEFORE", count * sizeof(LynraRule));
 LynraRule *new_rules = count ? malloc(count * sizeof(*new_rules)) : NULL;
 if (count && !new_rules) { load_diag("RULE ALLOC FAILED", count * sizeof(LynraRule)); return false; }
 load_diag("TIMER ALLOC BEFORE", timer_count * sizeof(TimerState));
 TimerState *new_timers = timer_count ? calloc(timer_count, sizeof(*new_timers)) : NULL;
 if (timer_count && !new_timers) { load_diag("TIMER ALLOC FAILED", timer_count * sizeof(TimerState)); free(new_rules); return false; }
 LynraRtcBinding *new_bindings = binding_count ? malloc(binding_count * sizeof(*new_bindings)) : NULL;
 if (binding_count && !new_bindings) { load_diag("RTC ALLOC FAILED", binding_count * sizeof(*new_bindings)); free(new_rules); free(new_timers); return false; }
 LynraAnalogBinding *new_analog = analog_count ? malloc(analog_count * sizeof(*new_analog)) : NULL;
 if (analog_count && !new_analog) { load_diag("ANALOG ALLOC FAILED", analog_count * sizeof(*new_analog)); free(new_rules); free(new_timers); free(new_bindings); return false; }
 load_diag("ALLOC OK", 0);
 if (analog_count) memcpy(new_analog, analog_bindings, analog_count * sizeof(*new_analog));
 if (binding_count) memcpy(new_bindings, bindings, binding_count * sizeof(*new_bindings));
 if (count) memcpy(new_rules, rules, count * sizeof(*new_rules));
 free(e->rules);
 free(e->rtc_bindings);
 free(e->analog_bindings);
 free(e->timer_storage);
 e->rtc_bindings = new_bindings;
 memcpy(e->rtc_index, rtc_index, sizeof(rtc_index));
 e->rtc_rule_mask = rtc_rule_mask;
 e->analog_bindings = new_analog;
 memcpy(e->analog_index, analog_index, sizeof(analog_index));
 e->analog_rule_mask = analog_rule_mask;
 e->rules = new_rules;
 e->timer_storage = new_timers;
 e->timer_count = timer_count;
 memset(e->timers, 0, sizeof(e->timers));
 size_t offset = 0;
 for (size_t i = 0; i < count; ++i) {
  e->timers[i] = new_timers + offset;
  offset += new_rules[i].action_count;
 }
 e->count = count;
lynra_plc_reset(e);
 load_diag("OLD PROGRAM RELEASED", 0);

return true;
}
/* Deterministic PRNG for repeatable PC tests and embedded behavior. */
static uint32_t random_delay(LynraPlcEngine *e, uint32_t upper_ms) {
 uint32_t x = e->random_state;
 x ^= x << 13; x ^= x >> 17; x ^= x << 5;
 e->random_state = x;
 return (uint32_t)((uint64_t)x % ((uint64_t)upper_ms + 1u));
}
static bool matches(const LynraPlcEngine *e, const LynraRule *r, uint32_t inputs, bool startup) {
 if (r->conditions[0].input_index == LYNRA_PLC_STARTUP_INPUT) return startup;
 if (r->expression_count) {
  bool stack[LYNRA_PLC_MAX_EXPR_TOKENS];
  unsigned depth = 0;
  for (unsigned t = 0; t < r->expression_count; ++t) {
   const LynraExprToken *x = &r->expression[t];
   if (x->op == LYNRA_EXPR_CONDITION) {
    const LynraCondition *cond = &r->conditions[x->condition_index];
    bool now = source_level(inputs, e->outputs, cond->input_index);
    bool before = source_level(e->previous_inputs, e->previous_sample_outputs, cond->input_index);
    stack[depth++] = cond->trigger == LYNRA_TRIGGER_HIGH ? now :
       cond->trigger == LYNRA_TRIGGER_LOW ? !now :
       cond->trigger == LYNRA_TRIGGER_RISING ? now && !before : !now && before;
   } else if (x->op == LYNRA_EXPR_NOT) {
    stack[depth - 1] = !stack[depth - 1];
   } else {
    bool rhs = stack[--depth];
    bool lhs = stack[depth - 1];
    stack[depth - 1] = x->op == LYNRA_EXPR_AND ? lhs && rhs :
                       x->op == LYNRA_EXPR_OR ? lhs || rhs : lhs != rhs;
   }
  }
  return stack[0];
 }
 unsigned matched = 0, previous_matched = 0;
 for (unsigned i = 0; i < r->condition_count; ++i) {
  const LynraCondition *c = &r->conditions[i];
  bool now = source_level(inputs, e->outputs, c->input_index);
  bool before = source_level(e->previous_inputs, e->previous_sample_outputs, c->input_index);
  bool yes = c->trigger == LYNRA_TRIGGER_HIGH ? now :
             c->trigger == LYNRA_TRIGGER_LOW ? !now :
             c->trigger == LYNRA_TRIGGER_RISING ? now && !before : !now && before;
  matched += yes;
  /* Edge evaluation compares the same logical conditions across scans. */
  bool prior_yes = c->trigger == LYNRA_TRIGGER_HIGH ? before :
                   c->trigger == LYNRA_TRIGGER_LOW ? !before : false;
  previous_matched += prior_yes;
 }
 switch (r->logic_operator) {
  case LYNRA_LOGIC_AND: return matched == r->condition_count;
  case LYNRA_LOGIC_AND_EDGE: return matched == r->condition_count && previous_matched != r->condition_count;
  case LYNRA_LOGIC_OR: return matched != 0;
  case LYNRA_LOGIC_XOR: return (matched & 1u) != 0;
  case LYNRA_LOGIC_NAND: return matched != r->condition_count;
  case LYNRA_LOGIC_NAND_EDGE: return matched != r->condition_count && previous_matched == r->condition_count;
  case LYNRA_LOGIC_NOR: case LYNRA_LOGIC_NOT: return matched == 0;
  default: return false;
 }
}
static LynraRtcResult cached_solar(void *context, LynraRtcDate date, LynraRtcSolarTimes *out) {
 LynraPlcEngine *e = context;
 for (unsigned i = 0; i < 5; ++i) {
  SolarCacheEntry *v = &e->solar_cache[i];
  if (v->occupied && v->date.year == date.year && v->date.month == date.month &&
      v->date.day == date.day) {
   if (v->result == LYNRA_RTC_TRUE) *out = v->times;
   return v->result;
  }
 }
 SolarCacheEntry *v = &e->solar_cache[e->solar_next];
 e->solar_next = (e->solar_next + 1) % 5;
 v->occupied = true; v->date = date;
 v->result = lynra_rtc_solar_times(&e->solar_location, date, &v->times);
 if (v->result == LYNRA_RTC_TRUE) *out = v->times;
 return v->result;
}

static bool matches_bound(LynraPlcEngine *e, size_t ri, uint32_t inputs,
    const LynraRtcNow *rtc, const LynraAnalogFrame *analog, bool *active) {
 const LynraRule *r = &e->rules[ri];
 bool values[LYNRA_PLC_MAX_CONDITIONS];
 bool rtc_fault = false, analog_fault = false;
 unsigned matched = 0;
 for (unsigned c = 0; c < r->condition_count; ++c) {
  const LynraCondition *cond = &r->conditions[c];
  if (cond->input_index == LYNRA_PLC_RTC_INPUT) {
   LynraRtcResult result = eval_rtc(&e->rtc_bindings[e->rtc_index[ri][c]-1],
                                      rtc, cached_solar, e);
   if (result != LYNRA_RTC_TRUE && result != LYNRA_RTC_FALSE) {
    rtc_fault = true;
    values[c] = false;
   } else values[c] = (result == LYNRA_RTC_TRUE) == (cond->trigger == LYNRA_TRIGGER_HIGH);
  } else if (cond->input_index == LYNRA_PLC_ANALOG_INPUT) {
   const uint8_t bit = (uint8_t)(1u << c);
   if (!lynra_analog_compare(&e->analog_bindings[e->analog_index[ri][c]-1],
       analog, (e->analog_latch[ri] & bit) != 0, &values[c])) analog_fault = true;
   if (values[c]) e->analog_latch[ri] |= bit;
   else e->analog_latch[ri] &= (uint8_t)~bit;
  } else {
   bool now = source_level(inputs, e->outputs, cond->input_index);
   bool before = source_level(e->previous_inputs, e->previous_sample_outputs, cond->input_index);
   values[c] = cond->trigger == LYNRA_TRIGGER_HIGH ? now :
               cond->trigger == LYNRA_TRIGGER_LOW ? !now :
               cond->trigger == LYNRA_TRIGGER_RISING ? now && !before : !now && before;
  }
  matched += values[c];
 }
 if (rtc_fault || analog_fault) {
  if (rtc_fault) e->rtc_fault_mask |= UINT32_C(1) << ri;
  if (analog_fault) e->analog_fault_mask |= UINT32_C(1) << ri;
  e->analog_latch[ri] = 0;
  return false;
 }
 if (r->expression_count) {
  bool stack[LYNRA_PLC_MAX_EXPR_TOKENS];
  unsigned depth = 0;
  for (unsigned t = 0; t < r->expression_count; ++t) {
   const LynraExprToken *x = &r->expression[t];
   if (x->op == LYNRA_EXPR_CONDITION) stack[depth++] = values[x->condition_index];
   else if (x->op == LYNRA_EXPR_NOT) stack[depth-1] = !stack[depth-1];
   else {
    bool rhs = stack[--depth], lhs = stack[depth-1];
    stack[depth-1] = x->op == LYNRA_EXPR_AND ? lhs && rhs :
                     x->op == LYNRA_EXPR_OR ? lhs || rhs : lhs != rhs;
   }
  }
  *active = stack[0]; return true;
 }
 switch (r->logic_operator) {
  case LYNRA_LOGIC_AND: *active = matched == r->condition_count; break;
  case LYNRA_LOGIC_OR: *active = matched != 0; break;
  case LYNRA_LOGIC_XOR: *active = (matched & 1u) != 0; break;
  case LYNRA_LOGIC_NAND: *active = matched != r->condition_count; break;
  case LYNRA_LOGIC_NOR: case LYNRA_LOGIC_NOT: *active = matched == 0; break;
  default: return false;
 }
 return true;
}

static uint64_t inhibit_rtc_rule(LynraPlcEngine *e, size_t i, uint64_t now_ms) {
 const LynraRule *r = &e->rules[i];
 if (e->cmd_waiting[i])
  emit_event(e, now_ms, i, e->cmd_pc[i], LYNRA_EVENT_WAIT_CANCEL, 0);
 e->rule_prev_active[i] = false;
 e->cmd_pc[i] = 0; e->cmd_running[i] = false; e->cmd_waiting[i] = false;
 e->cmd_wait_at[i] = 0; e->cmd_latch_mask[i] = 0;
 e->cmd_latch_values[i] = 0; e->cmd_follow_mask[i] = 0;
 memset(e->timers[i], 0, r->action_count * sizeof(TimerState));
 uint64_t mask = 0;
 for (unsigned j = 0; j < r->action_count; ++j)
  if (r->actions[j].output_index)
   mask |= target_mask(r->actions[j].output_index);
 e->output_control_mask &= ~mask;
 e->output_control_values &= ~mask;
 return mask;
}

uint32_t lynra_plc_get_rtc_fault_mask(const LynraPlcEngine *e) {
 return e && e->in_use ? e->rtc_fault_mask : 0;
}
bool lynra_plc_scan(LynraPlcEngine *e, uint64_t now_ms, uint32_t inputs) {
 return lynra_plc_scan_rtc(e, now_ms, inputs, NULL, NULL);
}
bool lynra_plc_scan_rtc(LynraPlcEngine *e, uint64_t now_ms, uint32_t inputs,
    const LynraRtcNow *rtc, const LynraRtcLocation *location) {
 return lynra_plc_scan_ex(e, now_ms, inputs, rtc, location, NULL);
}
uint32_t lynra_plc_get_analog_fault_mask(const LynraPlcEngine *e) {
 return e && e->in_use ? e->analog_fault_mask : 0;
}
bool lynra_plc_scan_ex(LynraPlcEngine *e, uint64_t now_ms, uint32_t inputs,
    const LynraRtcNow *rtc, const LynraRtcLocation *location, const LynraAnalogFrame *analog) {
 if (!e || !e->in_use || (e->has_last_scan && now_ms < e->last_scan)) return false;
 if (e->rtc_rule_mask) {
  LynraRtcLocation loc = {0};
  if (location) loc = *location;
  if (loc.valid != e->solar_location.valid ||
      loc.latitude_deg != e->solar_location.latitude_deg ||
      loc.longitude_deg != e->solar_location.longitude_deg ||
      loc.utc_offset_minutes != e->solar_location.utc_offset_minutes) {
   memset(e->solar_cache, 0, sizeof(e->solar_cache));
   e->solar_next = 0;
   e->solar_location = loc;
  }
 }
 e->rtc_fault_mask = 0;
 e->analog_fault_mask = 0;
 uint64_t inhibit_mask = 0;
 const bool startup = e->startup_pending;
 e->startup_pending = false;
 uint64_t result = e->output_control_values & e->output_control_mask;
 for (size_t i = 0; i < e->count; ++i) {
  const LynraRule *r = &e->rules[i];
  bool active;
  if ((e->rtc_rule_mask | e->analog_rule_mask) & (UINT32_C(1) << i)) {
   if (!matches_bound(e, i, inputs, rtc, analog, &active)) {
    inhibit_mask |= inhibit_rtc_rule(e, i, now_ms);
    result &= ~inhibit_mask;
    continue;
   }
  } else active = matches(e, r, inputs, startup);
  /* A trigger is a rule-level event, shared by all actions. */
  bool trigger_event = active && !e->rule_prev_active[i];
  e->rule_prev_active[i] = active;

   if (output_sequence(r) && has_wait(r)) {
       if (trigger_event && (!e->cmd_running[i] || r->run_policy == LYNRA_RUN_REPEAT)) {
           if (e->cmd_waiting[i])
               emit_event(e, now_ms, i, e->cmd_pc[i], LYNRA_EVENT_WAIT_CANCEL, 0);
           e->cmd_pc[i] = 0;
           e->cmd_running[i] = true;
           e->cmd_waiting[i] = false;
           /* Rearm only reached followers; latched commands retain their state. */
           for (unsigned j = 0; j < r->action_count; ++j) {
               const LynraAction *a = &r->actions[j];
               if (!e->timers[i][j].started ||
                   (a->type != LYNRA_OUTPUT_ON && a->type != LYNRA_OUTPUT_OFF)) continue;
               e->timers[i][j].started = false;
               uint64_t bit = target_mask(a->output_index);
               e->output_control_mask |= bit;
               if (a->type == LYNRA_OUTPUT_OFF) {
                   result |= bit; e->output_control_values |= bit;
               } else {
                   result &= ~bit; e->output_control_values &= ~bit;
               }
           }
       }
       /* Previously reached ON/OFF actions continue tracking the condition. */
       for (unsigned j = 0; j < r->action_count; ++j) {
           const LynraAction *a = &r->actions[j];
           if (!e->timers[i][j].started ||
               (a->type != LYNRA_OUTPUT_ON && a->type != LYNRA_OUTPUT_OFF)) continue;
           uint64_t bit = target_mask(a->output_index);
           bool value = a->type == LYNRA_OUTPUT_ON ? active : !active;
           e->output_control_mask |= bit;
           if (value) { result |= bit; e->output_control_values |= bit; }
           else { result &= ~bit; e->output_control_values &= ~bit; }
       }
       while (e->cmd_running[i] && e->cmd_pc[i] < r->action_count) {
           unsigned j = e->cmd_pc[i];
           const LynraAction *a = &r->actions[j];
           if (a->type == LYNRA_CMD_WAIT) {
               if (!e->cmd_waiting[i]) {
                   e->cmd_waiting[i] = true;
                   e->cmd_wait_at[i] = now_ms;
                    emit_event(e, now_ms, i, e->cmd_pc[i], LYNRA_EVENT_WAIT_START, a->t_ms);
               }
               if (now_ms - e->cmd_wait_at[i] < a->t_ms) break;
               emit_event(e, now_ms, i, e->cmd_pc[i], LYNRA_EVENT_WAIT_DONE, a->t_ms);
               e->cmd_waiting[i] = false;
           } else {
               uint64_t bit = target_mask(a->output_index);
               /* The last reached action for this output replaces its previous mode. */
               for (unsigned k = 0; k < r->action_count; ++k)
                   if (r->actions[k].output_index == a->output_index)
                       e->timers[i][k].started = false;
               bool value;
               switch (a->type) {
               case LYNRA_OUTPUT_ON: value = active; e->timers[i][j].started = true; break;
               case LYNRA_OUTPUT_OFF: value = !active; e->timers[i][j].started = true; break;
               case LYNRA_OUTPUT_SET: value = true; break;
               case LYNRA_OUTPUT_RESET: value = false; break;
               default: value = (result & bit) == 0; break;
               }
               e->output_control_mask |= bit;
               if (value) { result |= bit; e->output_control_values |= bit; }
               else { result &= ~bit; e->output_control_values &= ~bit; }
           }
           ++e->cmd_pc[i];
       }
       if (e->cmd_pc[i] >= r->action_count) e->cmd_running[i] = false;
       continue;
   }
   if (r->actions[0].type >= LYNRA_OUTPUT_ON) {
       for (unsigned j = 0; j < r->action_count; ++j) {
           const LynraAction *a = &r->actions[j];
           uint64_t bit = target_mask(a->output_index);
           bool execute = (a->type == LYNRA_OUTPUT_ON || a->type == LYNRA_OUTPUT_OFF || trigger_event);
           if (!execute) continue;
           bool value = false;
           if (a->type == LYNRA_OUTPUT_ON) value = active;
           else if (a->type == LYNRA_OUTPUT_OFF) value = !active;
           else if (a->type == LYNRA_OUTPUT_SET) value = true;
           else if (a->type == LYNRA_OUTPUT_RESET) value = false;
           else value = (result & bit) == 0;
           e->output_control_mask |= bit;
           if (value) { result |= bit; e->output_control_values |= bit; }
           else { result &= ~bit; e->output_control_values &= ~bit; }
       }
       continue;
   }
   if (r->actions[0].type >= LYNRA_CMD_WAIT) {
       if (trigger_event && (!e->cmd_running[i] || r->run_policy == LYNRA_RUN_REPEAT)) {
           if (e->cmd_waiting[i])
               emit_event(e, now_ms, i, e->cmd_pc[i], LYNRA_EVENT_WAIT_CANCEL, 0);
           e->cmd_pc[i] = 0;
           e->cmd_running[i] = true;
           e->cmd_waiting[i] = false;
           e->cmd_follow_mask[i] = 0;
       }
       /* Execute immediate commands in one scan; WAIT yields to the next scan. */
       while (e->cmd_running[i] && e->cmd_pc[i] < r->action_count) {
           const LynraAction *a = &r->actions[e->cmd_pc[i]];
           if (a->type == LYNRA_CMD_WAIT) {
               if (!e->cmd_waiting[i]) {
                   e->cmd_waiting[i] = true;
                   e->cmd_wait_at[i] = now_ms;
                    emit_event(e, now_ms, i, e->cmd_pc[i], LYNRA_EVENT_WAIT_START, a->t_ms);
               }
               if (now_ms - e->cmd_wait_at[i] < a->t_ms) break;
               emit_event(e, now_ms, i, e->cmd_pc[i], LYNRA_EVENT_WAIT_DONE, a->t_ms);
               e->cmd_waiting[i] = false;
           } else {
               uint64_t bit = target_mask(a->output_index);
               if (a->type == LYNRA_CMD_FOLLOW) {
                   e->cmd_follow_mask[i] |= bit;
               } else {
                   e->cmd_latch_mask[i] |= bit;
                   if (a->type == LYNRA_CMD_SET) e->cmd_latch_values[i] |= bit;
                   else e->cmd_latch_values[i] &= ~bit;
               }
           }
           e->cmd_pc[i]++;
       }
       if (e->cmd_pc[i] >= r->action_count) e->cmd_running[i] = false;
  /* Command output arbitration: later command rules take precedence. */
      uint64_t mask = e->cmd_latch_mask[i];
      uint64_t bits = e->cmd_latch_values[i];
      for (unsigned j = 0; j < e->rules[i].action_count; ++j) {
          const LynraAction *a = &e->rules[i].actions[j];
          if (a->type != LYNRA_CMD_FOLLOW) continue;
          uint64_t bit = target_mask(a->output_index);
          if (!(e->cmd_follow_mask[i] & bit)) continue;
          mask |= bit;
          if (source_level(inputs, e->outputs, a->follow_input_index)) bits |= bit;
          else bits &= ~bit;
      }
      result = (result & ~mask) | (bits & mask);

       continue;
   }
  bool rule_accept_trigger = trigger_event;
  for (unsigned j = 0; j < r->action_count; ++j) {
   const LynraAction *a = &r->actions[j];
   TimerState *s = &e->timers[i][j];
   bool on = false;
   /* Rule-level trigger admission, separate from timer output state.
      A new activation is accepted when idle, or while running in REPEAT.
      LEVEL conditions generate a new event only after deactivation. */
     /* ON/OFF delay RESET has priority over virtual and physical triggers.
        A reset permanently consumes the one-shot virtual startup until
        the engine/program is reset, while physical inputs remain usable. */
     if (a->type == LYNRA_TIMER_ON_OFF_DELAY &&
         a->reset_input_index != 0 &&
         source_level(inputs, e->outputs, a->reset_input_index)) {
                   if (!source_level(e->previous_inputs, e->previous_sample_outputs, a->reset_input_index))
              emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_RESET, 0);
          memset(s, 0, sizeof(*s));
          s->virtual_started = true;
         s->physical_taken_over = true;
         s->execution_state = LYNRA_EXEC_IDLE;
         continue;
     }
     /* Virtual startup applies only to supported timer types. */
     const bool physical_active = active;
     const bool virtual_enabled = a->virtual_start &&
         (a->type == LYNRA_TIMER_ON_OFF_DELAY ||
          (a->type >= LYNRA_TIMER_WIPING_RELAY &&
           a->type <= LYNRA_TIMER_RANDOM_GENERATOR));
     bool virtual_event = false;
     if (virtual_enabled && !s->physical_taken_over) {
         if (physical_active) {
             memset(s, 0, sizeof(*s));
             s->virtual_started = true;
             s->physical_taken_over = true;
             virtual_event = true;
         } else if (!s->virtual_started) {
             s->virtual_started = true;
             virtual_event = true;
         }
     }
     bool active = physical_active ||
         (virtual_enabled && !s->physical_taken_over);
     bool trigger_event = rule_accept_trigger || virtual_event;
 bool reset_rising = false;

if (a->reset_input_index != 0) {
    reset_rising = source_level(inputs, e->outputs, a->reset_input_index) &&
        !source_level(e->previous_inputs, e->previous_sample_outputs, a->reset_input_index);
}
   if (a->type == LYNRA_TIMER_ON_OFF_DELAY && r->condition_count == 1 &&
       (r->conditions[0].trigger == LYNRA_TRIGGER_RISING ||
        r->conditions[0].trigger == LYNRA_TRIGGER_FALLING)) {
    /* EDGE: wait TH, ON for TA (stored in tl_ms). TA=0 holds ON until reset. */
     if (trigger_event &&
         ((!s->started && !s->output_on) ||
          (a->retrigger && s->started && !s->output_on && s->pulse_phase == 0) ||
          (!a->repeat && !a->retrigger && s->output_on))) {
       /* Retrigger ON: restart TH only while waiting (Q OFF).
          Retrigger OFF: ignore while waiting; restart after Q turns ON. */
      emit_event(e, now_ms, i, j, s->started ? LYNRA_EVENT_TIMER_RETRIGGER : LYNRA_EVENT_TIMER_START, a->th_ms);
      s->started = true;
      s->started_at = now_ms;
      s->pulse_phase = 0;
       s->output_on = false;
      s->execution_state = LYNRA_EXEC_RUNNING;
    }
    /* Catch up over elapsed TH/TA boundaries, including sparse scans. */
    unsigned phase_guard = 0;
    while (s->started && phase_guard++ < 1024) {
      if (s->pulse_phase == 0) {
        if (now_ms - s->started_at < a->th_ms) break;
        s->started_at += a->th_ms;
        s->pulse_phase = 1;
        s->output_on = true;
        emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_PHASE, 1);
        if (a->tl_ms == 0) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_DONE, 0);
        if (a->tl_ms == 0) {
          s->started = false;
          s->execution_state = LYNRA_EXEC_COMPLETED;
          break;
        }
      } else {
        if (now_ms - s->started_at < a->tl_ms) break;
        s->started_at += a->tl_ms;
        s->output_on = false;
        emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_PHASE, 0);
        emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_DONE, 0);
        if (a->repeat) {
          s->pulse_phase = 0;
          s->execution_state = LYNRA_EXEC_RUNNING;
        } else {
          s->started = false;
          s->execution_state = LYNRA_EXEC_COMPLETED;
        }
      }
    }
    on = s->output_on;
   }
   else if (a->type == LYNRA_TIMER_ON_OFF_DELAY) {
    // Each input transition restarts its own delay; opposite transitions cancel it.
    const bool new_delay = active != s->prev_match || !s->started;
    if (new_delay) {
     if (s->execution_state == LYNRA_EXEC_RUNNING) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_CANCEL, 0);
     s->started = true;
     s->started_at = now_ms;
     uint32_t upper = active ? a->th_ms : a->tl_ms;
      bool random_mode = active ? a->th_random != 0 : a->tl_random != 0;
      s->transition_delay_ms = random_mode ? random_delay(e, upper) : upper;
    }
    uint32_t delay = s->transition_delay_ms;
    if (new_delay) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_START, delay);
    if (now_ms - s->started_at >= delay) {
     if (new_delay || s->execution_state == LYNRA_EXEC_RUNNING) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_DONE, 0);
     s->output_on = active;
    }
    on = s->output_on;
    s->execution_state = now_ms - s->started_at >= delay ?
      LYNRA_EXEC_COMPLETED : LYNRA_EXEC_RUNNING;
   }
   if (a->type == LYNRA_TIMER_WIPING_RELAY) {
    // Rising edge starts one pulse; a falling edge ends it immediately.
    // Holding the trigger HIGH cannot restart an expired pulse.
    if (!active) {
     if (s->started) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_CANCEL, 0);
     s->started = false;
     s->output_on = false;
    } else if (!s->prev_match) {
     emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_START, a->t_ms);
     s->started = true;
     s->started_at = now_ms;
     s->output_on = true;
    }
    if (s->started && now_ms - s->started_at >= a->t_ms) {
     emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_DONE, 0);
     s->started = false;
     s->output_on = false;
    }
    on = s->output_on;
    if (s->started) s->execution_state = LYNRA_EXEC_RUNNING;
    else if (!active) s->execution_state = LYNRA_EXEC_IDLE;
    else if (s->execution_state == LYNRA_EXEC_RUNNING)
     s->execution_state = LYNRA_EXEC_COMPLETED;
   }
   if (a->type == LYNRA_TIMER_EDGE_WIPING_RELAY) {
    /* Phase 0 = TL (OFF), phase 1 = TH (ON). Each phase draws once. */
    if (reset_rising) {
     emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_RESET, 0);
     s->started = false;
     s->output_on = false;
     s->execution_state = LYNRA_EXEC_IDLE;
    } else if (trigger_event && (!s->started || a->retrigger)) {
     emit_event(e, now_ms, i, j, s->started ? LYNRA_EVENT_TIMER_RETRIGGER : LYNRA_EVENT_TIMER_START, 0);
     s->started = true;
     s->started_at = now_ms;
     s->pulse_phase = 0; /* number of completed ON pulses */
     s->output_on = false;
     s->edge_phase_delay_ms = a->tl_random ? random_delay(e, a->tl_ms) : a->tl_ms;
     s->execution_state = LYNRA_EXEC_RUNNING;
    }
    if (s->started) {
     /* Catch up on scans that skip phase boundaries. Zero-length random
        phases are processed immediately; the finite guard prevents a
        pathological infinite loop for N=0 with repeated zero draws. */
     unsigned guard = 0;
     while (s->started && now_ms - s->started_at >= s->edge_phase_delay_ms && guard++ < 1024) {
      s->started_at += s->edge_phase_delay_ms;
      if (!s->output_on) {
       s->output_on = true;
       emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_PHASE, 1);
       s->edge_phase_delay_ms = a->th_random ? random_delay(e, a->th_ms) : a->th_ms;
      } else {
       s->pulse_phase++;
       emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_PHASE, 0);
       if (a->n != 0 && s->pulse_phase >= a->n) {
        emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_DONE, 0);
        if (a->repeat) {
         s->pulse_phase = 0;
        } else {
         s->started = false;
         s->execution_state = LYNRA_EXEC_COMPLETED;
         s->output_on = false;
         break;
        }
       }
       s->output_on = false;
       s->edge_phase_delay_ms = a->tl_random ? random_delay(e, a->tl_ms) : a->tl_ms;
      }
     }
     /* If random zero-duration phases exceed the guard, defer the rest
        until the next scan to keep the scan bounded. */
     if (s->started) s->execution_state = LYNRA_EXEC_RUNNING;
    }
    on = s->started && s->output_on;
   }
   if (a->type == LYNRA_TIMER_ASYNC_PULSE) {
    // En HIGH: start with an ON phase, then repeat TH ON / TL OFF.
    // En LOW: stop immediately; the next activation starts a fresh ON phase.
    if (!active) {
      if (s->started) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_CANCEL, 0);
     s->started = false;
     on = false;
    } else {
     if (!s->started) {
       emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_START, a->th_ms);
      s->started = true;
      s->started_at = now_ms;
     }
     uint64_t elapsed = now_ms - s->started_at;
     uint64_t period = (uint64_t)a->th_ms + a->tl_ms;
     on = (elapsed % period) < a->th_ms;
    }
    if (active && on != s->event_phase) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_PHASE, on);
     s->event_phase = on;
     s->execution_state = active ? LYNRA_EXEC_RUNNING : LYNRA_EXEC_IDLE;
   }
   if (a->type == LYNRA_TIMER_RANDOM_GENERATOR) {
    // LOGO random generator: each En transition is delayed randomly.
    // TH bounds ON delay; TL bounds OFF delay. Not a free-running oscillator.
    if (active != s->prev_match) {
     if (s->random_pending) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_CANCEL, 0);
     s->random_pending = true;
     s->random_target = active;
     uint32_t upper = active ? a->th_ms : a->tl_ms;
     uint64_t delay = random_delay(e, upper);
     emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_START, (int64_t)delay);
     s->random_due_ms = UINT64_MAX - now_ms < delay ? UINT64_MAX : now_ms + delay;
    }
    // Reversing En before expiry cancels the old transition.
    if (s->random_pending && now_ms >= s->random_due_ms) {
     emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_DONE, 0);
     s->output_on = s->random_target;
     s->random_pending = false;
    }
    on = s->output_on;
    s->execution_state = s->random_pending ? LYNRA_EXEC_RUNNING :
      s->execution_state == LYNRA_EXEC_RUNNING || active != s->prev_match ||
      s->execution_state == LYNRA_EXEC_COMPLETED ? LYNRA_EXEC_COMPLETED : LYNRA_EXEC_IDLE;
   }
   if (a->type == LYNRA_TIMER_STAIRWAY) {
    // LOGO stairway: rising Trg sets Q; falling Trg starts countdown T.
    // A new rising edge while timing retriggers the stairway cycle.
    if (reset_rising) {
     emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_RESET, 0);
    s->started = false;
    s->output_on = false;
    s->stairway_suppress_release = false;
    s->execution_state = LYNRA_EXEC_IDLE;
}
		
		if (!reset_rising && active && !s->prev_match) {
    if (!s->output_on || !s->started || a->retrigger) {
       if (s->started) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_CANCEL, 0);
      s->output_on = true;
      s->started = false;
      s->stairway_suppress_release = false;
     } else {
      // ONCE: ignored press must not restart the countdown on release.
      s->stairway_suppress_release = true;
     }
    }
    if (!reset_rising && !active && s->prev_match) {
     if (s->stairway_suppress_release) {
      s->stairway_suppress_release = false;
     } else if (s->output_on) {
       emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_START, a->t_ms);
      s->started = true;
      s->started_at = now_ms;
     }
    }
    on = s->output_on;
    if (s->started && !reset_rising) {
     uint64_t elapsed = now_ms - s->started_at;
     if (elapsed >= a->t_ms) {
     emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_DONE, 0);
    s->started = false;
    s->output_on = false;
    on = false;
}else if (a->warning_before_ms && a->warning_off_ms) {
      uint64_t warning_start = (uint64_t)a->t_ms - a->warning_before_ms;
      if (elapsed >= warning_start &&
          elapsed < warning_start + a->warning_off_ms)
       on = false;
     }
    }
    s->execution_state = s->started ? LYNRA_EXEC_RUNNING :
      s->output_on ? LYNRA_EXEC_RUNNING :
      s->execution_state == LYNRA_EXEC_RUNNING ? LYNRA_EXEC_COMPLETED : LYNRA_EXEC_IDLE;
   }
   if (a->type == LYNRA_TIMER_MULTI_FUNCTION) {
    // Short press: timed output, T begins on release.
    // Long press (TL): permanent ON. Next press switches OFF.
    const bool was_permanent = s->multi_permanent;
     bool rising = active && !s->prev_match;
    bool falling = !active && s->prev_match;
    if (rising) {
				if (s->output_on) {
						s->multi_cancel_press = true;
				} else {
						s->output_on = true;
						s->started = false;
						s->multi_permanent = false;
						s->multi_cancel_press = false;
						s->started_at = now_ms;
				}
		}
    if (active && s->output_on && !s->multi_cancel_press &&
						now_ms - s->started_at >= a->tl_ms && !s->started)
				 s->multi_permanent = true;
				if (falling) {
				if (s->multi_cancel_press) {
                        emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_CANCEL, 0);
						s->output_on = false;
						s->started = false;
						s->multi_permanent = false;
						s->multi_cancel_press = false;
				} else if (s->output_on && !s->multi_permanent) {
						if (now_ms - s->started_at >= a->tl_ms) {
								s->multi_permanent = true;
						} else {
								emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_START, a->t_ms);
                                s->started = true;
								s->started_at = now_ms;
						}
				}
		}
    if (!was_permanent && s->multi_permanent) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_PERMANENT, 1);
     on = s->output_on;
    if (s->started && s->output_on) {
     uint64_t elapsed = now_ms - s->started_at;
     if (elapsed >= a->t_ms) {
       emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_DONE, 0);
      s->started = false; s->output_on = false; on = false;
     } else if (a->warning_before_ms && a->warning_off_ms) {
      uint64_t warning_start = (uint64_t)a->t_ms - a->warning_before_ms;
      if (elapsed >= warning_start && elapsed < warning_start + a->warning_off_ms)
       on = false;
     }
    }
    s->execution_state = s->started ? LYNRA_EXEC_RUNNING :
      s->output_on ? (s->multi_permanent ? LYNRA_EXEC_COMPLETED : LYNRA_EXEC_RUNNING) :
      s->execution_state == LYNRA_EXEC_RUNNING ? LYNRA_EXEC_COMPLETED : LYNRA_EXEC_IDLE;
   }
      if (a->type == LYNRA_TIMER_STOPWATCH) {
     /* Virtual EN starts on the first scan. First physical EN takes over
        with a fresh elapsed time; subsequent EN cycles retain pause/resume. */
     if (a->virtual_start && !s->physical_taken_over) {
         if (physical_active) {
              if (s->started || s->elapsed_ms || s->output_on) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_RESET, 0);
             s->physical_taken_over = true;
             s->virtual_started = true;
             s->started = false;
             s->elapsed_ms = 0;
             s->output_on = false;
         } else if (!s->virtual_started) {
             s->virtual_started = true;
         }
     }
     const bool stopwatch_en = physical_active ||
         (a->virtual_start && s->virtual_started && !s->physical_taken_over);
    bool reset = a->reset_input_index &&
        source_level(inputs, e->outputs, a->reset_input_index);

    if (reset) {
         if (reset_rising) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_RESET, 0);
        s->started = false;
        s->elapsed_ms = 0;
        s->output_on = false;
    } else {
        if (stopwatch_en) {
            if (!s->started) {
                 emit_event(e, now_ms, i, j, s->elapsed_ms ? LYNRA_EVENT_TIMER_RESUME : LYNRA_EVENT_TIMER_START, 0);
                s->started = true;
                s->started_at = now_ms;
            }
        } else if (s->started) {
            uint64_t delta = now_ms - s->started_at;
            s->elapsed_ms =
                UINT64_MAX - s->elapsed_ms < delta
                    ? UINT64_MAX
                    : s->elapsed_ms + delta;
            s->started = false;
             emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_PAUSE, 0);
        }

        uint64_t total = s->elapsed_ms;

        if (s->started) {
            uint64_t delta = now_ms - s->started_at;
            total = UINT64_MAX - total < delta
                ? UINT64_MAX
                : total + delta;
        }

        if (total >= a->t_ms) {
            if (!s->output_on) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_DONE, 0);
            s->output_on = true;
        }
    }

    on = s->output_on;

    s->execution_state = s->output_on
        ? LYNRA_EXEC_COMPLETED
        : (s->started || s->elapsed_ms > 0)
            ? LYNRA_EXEC_RUNNING
            : LYNRA_EXEC_IDLE;
}
   if (a->type == LYNRA_COUNTER_UP_DOWN) {
    const int32_t previous_counter = s->counter_value;
    bool cnt = source_level(inputs, e->outputs, a->counter_input_index);

    bool reset = a->reset_input_index != 0 &&
        source_level(inputs, e->outputs, a->reset_input_index);

    if (reset) {
        s->counter_value = a->counter_start_value;
        s->output_on = false;
    } else if (cnt && !s->counter_prev_cnt) {
        bool down = a->direction_input_index != 0 &&
            source_level(inputs, e->outputs, a->direction_input_index);

        if (down) {
            if (s->counter_value > INT32_MIN)
                s->counter_value--;
        } else {
            if (s->counter_value < INT32_MAX)
                s->counter_value++;
        }
    }

    if (!reset) {
    if (a->counter_on >= a->counter_off) {
        if (s->counter_value >= a->counter_on)
            s->output_on = true;
        else if (s->counter_value <= a->counter_off)
            s->output_on = false;
    } else {
        if (s->counter_value <= a->counter_on)
            s->output_on = true;
        else if (s->counter_value >= a->counter_off)
            s->output_on = false;
    }
}

    if (s->counter_value != previous_counter)
        emit_event(e, now_ms, i, j, LYNRA_EVENT_COUNTER_CHANGED, s->counter_value);
    s->counter_prev_cnt = cnt;
    on = s->output_on;

    s->execution_state = on
        ? LYNRA_EXEC_COMPLETED
        : LYNRA_EXEC_IDLE;
}
if (a->type == LYNRA_COUNTER_HOURS) {
    bool en = a->hours_enable_input_index != 0 &&
        source_level(inputs, e->outputs, a->hours_enable_input_index);

    bool reset = a->reset_input_index != 0 &&
        source_level(inputs, e->outputs, a->reset_input_index);

    bool reset_all = a->hours_reset_all_input_index != 0 &&
        source_level(inputs, e->outputs, a->hours_reset_all_input_index);

    uint64_t delta = e->has_last_scan
        ? now_ms - e->last_scan : 0;

    const bool was_on = s->output_on;
    const bool was_en = a->hours_enable_input_index && source_level(e->previous_inputs, e->previous_sample_outputs, a->hours_enable_input_index);
    if (en != was_en) emit_event(e, now_ms, i, j, en ? LYNRA_EVENT_TIMER_RESUME : LYNRA_EVENT_TIMER_PAUSE, 0);
    if (reset_all) {
        if (!source_level(e->previous_inputs, e->previous_sample_outputs, a->hours_reset_all_input_index)) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_RESET, 1);
        s->hours_elapsed_ms = 0;
        s->hours_total_ms = 0;
        s->output_on = false;
    } else {
        bool previous_en = a->hours_enable_input_index != 0 &&
    source_level(e->previous_inputs, e->previous_sample_outputs, a->hours_enable_input_index);

if (en && previous_en) {
    if (!reset) {
        s->hours_elapsed_ms =
            UINT64_MAX - s->hours_elapsed_ms < delta
                ? UINT64_MAX : s->hours_elapsed_ms + delta;
    }

    s->hours_total_ms =
        UINT64_MAX - s->hours_total_ms < delta
            ? UINT64_MAX : s->hours_total_ms + delta;
}

        if (reset) {
            if (reset_rising) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_RESET, 0);
            s->hours_elapsed_ms = 0;
            s->output_on = false;
        } else if (s->hours_elapsed_ms >= a->hours_target_ms) {
            s->output_on = true;
        }
    }

    if (!was_on && s->output_on) emit_event(e, now_ms, i, j, LYNRA_EVENT_TIMER_DONE, 0);
    on = s->output_on;

    s->execution_state = on
        ? LYNRA_EXEC_COMPLETED
        : en ? LYNRA_EXEC_RUNNING : LYNRA_EXEC_IDLE;
}
	 if (a->type == LYNRA_THRESHOLD_TRIGGER) {
    bool fre = source_level(inputs, e->outputs, a->threshold_input_index);

    uint64_t gate_ms = a->threshold_gate_ms;

    if (!s->started) {
        s->started = true;
        s->threshold_window_start_ms += now_ms;
    }

    // Yalnızca yükselen kenarları say.
    if (fre && !s->threshold_prev_input) {
        if (s->threshold_count < UINT32_MAX)
            s->threshold_count++;
    }
    s->threshold_prev_input = fre;

    // Ölçüm penceresi tamamlandı.
    if (now_ms - s->threshold_window_start_ms >= gate_ms) {
			// Birden fazla ölçüm penceresi kaçırılmışsa
// ölçümü geçersiz say, Q durumunu koru.
if (now_ms - s->threshold_window_start_ms >= 2 * gate_ms) {
    emit_event(e, now_ms, i, j, LYNRA_EVENT_THRESHOLD_INVALID, 0);
    s->threshold_count = 0;
    s->threshold_last_count = 0;
    s->threshold_window_start_ms = now_ms;
    s->threshold_prev_input = fre;

    on = s->output_on;
    s->execution_state = on
        ? LYNRA_EXEC_COMPLETED
        : LYNRA_EXEC_RUNNING;

    goto threshold_done;
}
        uint32_t fa = s->threshold_count;
        if (fa != s->threshold_last_count) emit_event(e, now_ms, i, j, LYNRA_EVENT_THRESHOLD_CHANGED, fa);
        s->threshold_last_count = fa;
        s->threshold_count = 0;
        s->threshold_window_start_ms = now_ms;

        if (a->threshold_on >= a->threshold_off) {
            // Histerezisli kontrol
            if (fa > a->threshold_on)
                s->output_on = true;
            else if (fa <= a->threshold_off)
                s->output_on = false;
        } else {
            // Frekans aralığı kontrolü
            s->output_on =
                fa >= a->threshold_on &&
                fa < a->threshold_off;
        }
				threshold_done:;
    }

    on = s->output_on;

    s->execution_state = on
        ? LYNRA_EXEC_COMPLETED
        : LYNRA_EXEC_RUNNING;
}
	 if (on) result |= target_mask(a->output_index);
   s->prev_match = active;
  }
 }
 e->output_control_mask &= ~inhibit_mask;
 e->output_control_values &= ~inhibit_mask;
 e->previous_sample_outputs = e->outputs;
 e->outputs = result & ~inhibit_mask; e->previous_inputs = inputs; e->last_scan = now_ms; e->has_last_scan = true;
 return true;
}
size_t lynra_plc_get_rule_count(const LynraPlcEngine *e)
{
    return e && e->in_use ? e->count : 0;
}
bool lynra_plc_get_action_info(
    const LynraPlcEngine *e,
    size_t rule_index,
    size_t action_index,
    LynraActionType *type,
    size_t *action_count)
{
    if (!e || !e->in_use || rule_index >= e->count)
        return false;

    const LynraRule *r = &e->rules[rule_index];

    if (action_count)
        *action_count = r->action_count;

    if (type) {
        if (action_index >= r->action_count)
            return false;

        *type = r->actions[action_index].type;
    }

    return true;
}
uint32_t lynra_plc_get_inputs(const LynraPlcEngine *e)
{
    return e && e->in_use ? e->previous_inputs : 0;
}
uint32_t lynra_plc_get_outputs(const LynraPlcEngine *e) { return e && e->in_use ? (uint32_t)e->outputs : 0; }
uint32_t lynra_plc_get_markers(const LynraPlcEngine *e) {
 return e && e->in_use ? (uint32_t)(e->outputs >> 32) : 0;
}

bool lynra_plc_get_stopwatch(const LynraPlcEngine *e, size_t rule_index,
                            size_t action_index, uint64_t *value) {
 if (!e || !e->in_use || !value || rule_index >= e->count) return false;
 const LynraRule *r = &e->rules[rule_index];
 if (action_index >= r->action_count) return false;
 const LynraAction *a = &r->actions[action_index];
 if (a->type != LYNRA_TIMER_STOPWATCH) return false;
 const TimerState *s = &e->timers[rule_index][action_index];
 uint64_t elapsed = s->elapsed_ms;
 if (s->started && e->has_last_scan) {
  uint64_t delta = e->last_scan - s->started_at;
  elapsed = UINT64_MAX - elapsed < delta ? UINT64_MAX : elapsed + delta;
 }
 uint64_t divisor = a->stopwatch_time_base == 0 ? 1u :
                    a->stopwatch_time_base == 1 ? 1000u : 60000u;
 *value = elapsed / divisor;
 return true;
}

/* Lifecycle support is added per timer type after its semantics are tested. */
bool lynra_plc_get_action_state(const LynraPlcEngine *e, size_t rule_index,
                                size_t action_index, LynraExecutionState *state) {
 if (!e || !e->in_use || !state || rule_index >= e->count) return false;
 const LynraRule *r = &e->rules[rule_index];
 if (action_index >= r->action_count) return false;
 LynraActionType type = r->actions[action_index].type;
 if (output_sequence(r) && has_wait(r)) {
     *state = action_index < e->cmd_pc[rule_index] ? LYNRA_EXEC_COMPLETED :
         (e->cmd_running[rule_index] && action_index == e->cmd_pc[rule_index]) ?
         LYNRA_EXEC_RUNNING : LYNRA_EXEC_IDLE;
     return true;
 }
 if (type >= LYNRA_CMD_WAIT && type <= LYNRA_CMD_RESET) {
     *state = e->cmd_running[rule_index] ? LYNRA_EXEC_RUNNING :
         e->cmd_pc[rule_index] >= r->action_count ? LYNRA_EXEC_COMPLETED : LYNRA_EXEC_IDLE;
     return true;
 }
 if (type != LYNRA_TIMER_STAIRWAY &&
     type != LYNRA_TIMER_MULTI_FUNCTION &&
     type != LYNRA_TIMER_STOPWATCH &&
     type != LYNRA_TIMER_RANDOM_GENERATOR &&
     type != LYNRA_TIMER_ON_OFF_DELAY &&
     type != LYNRA_TIMER_EDGE_WIPING_RELAY &&
     type != LYNRA_TIMER_WIPING_RELAY &&
     type != LYNRA_TIMER_ASYNC_PULSE) return false;
 *state = e->timers[rule_index][action_index].execution_state;
 return true;
}
bool lynra_plc_get_rule_state(const LynraPlcEngine *e, size_t rule_index,
                              LynraExecutionState *state) {
 if (!e || !e->in_use || !state || rule_index >= e->count) return false;
 const LynraRule *r = &e->rules[rule_index];
 bool any_running = false, any_completed = false;
 for (unsigned j = 0; j < r->action_count; ++j) {
  LynraExecutionState current;
  if (!lynra_plc_get_action_state(e, rule_index, j, &current)) return false;
  if (current == LYNRA_EXEC_RUNNING) any_running = true;
  if (current == LYNRA_EXEC_COMPLETED) any_completed = true;
 }
 *state = any_running ? LYNRA_EXEC_RUNNING :
          any_completed ? LYNRA_EXEC_COMPLETED : LYNRA_EXEC_IDLE;
 return true;
}
bool lynra_plc_get_counter(
    const LynraPlcEngine *e,
    size_t rule_index,
    size_t action_index,
    int32_t *value)
{
    if (!e || !e->in_use || !value ||
        rule_index >= e->count)
        return false;

    const LynraRule *r = &e->rules[rule_index];

    if (action_index >= r->action_count)
        return false;

    if (r->actions[action_index].type !=
        LYNRA_COUNTER_UP_DOWN)
        return false;

    *value = e->timers[rule_index][action_index].counter_value;
    return true;
}
bool lynra_plc_get_hours(
    const LynraPlcEngine *e,
    size_t rule_index,
    size_t action_index,
    uint64_t *elapsed_ms,
    uint64_t *total_ms)
{
    if (!e || !e->in_use || !elapsed_ms || !total_ms ||
        rule_index >= e->count)
        return false;

    const LynraRule *r = &e->rules[rule_index];

    if (action_index >= r->action_count ||
        r->actions[action_index].type != LYNRA_COUNTER_HOURS)
        return false;

    const TimerState *s = &e->timers[rule_index][action_index];

    *elapsed_ms = s->hours_elapsed_ms;
    *total_ms = s->hours_total_ms;

    return true;
}
bool lynra_plc_get_threshold(
    const LynraPlcEngine *e,
    size_t rule_index,
    size_t action_index,
    uint32_t *pulse_count)
{
    if (!e || !e->in_use || !pulse_count ||
        rule_index >= e->count)
        return false;

    const LynraRule *r = &e->rules[rule_index];

    if (action_index >= r->action_count ||
        r->actions[action_index].type != LYNRA_THRESHOLD_TRIGGER)
        return false;

    *pulse_count =
        e->timers[rule_index][action_index].threshold_last_count;

    return true;
}
/* Diagnostic fields: transport-independent and read-only until explicitly written. */
static LynraFieldValue diag_u64(uint64_t n) {
    return n > INT64_MAX ? INT64_MAX : (LynraFieldValue)n;
}
#define DIAG_ADD(out, field, val) do { \
    if ((out)->count >= LYNRA_MAX_PARAMETERS) return false; \
    (out)->items[(out)->count++] = (LynraParameter){LYNRA_FIELD_##field, (LynraFieldValue)(val)}; \
} while (0)

bool lynra_plc_get_parameters(const LynraPlcEngine *e, size_t ri, size_t ai,
                              LynraParameters *parameters) {
    if (!e || !e->in_use || !parameters || ri >= e->count ||
        ai >= e->rules[ri].action_count) return false;
    const LynraAction *a = &e->rules[ri].actions[ai];
    parameters->count = 0;
    switch (a->type) {
    case LYNRA_TIMER_ON_OFF_DELAY:
        DIAG_ADD(parameters, REPEAT, a->repeat);
        DIAG_ADD(parameters, RETRIGGER, a->retrigger);
        DIAG_ADD(parameters, TH_MS, a->th_ms);
        DIAG_ADD(parameters, TL_MS, a->tl_ms);
        DIAG_ADD(parameters, TH_RANDOM, a->th_random);
        DIAG_ADD(parameters, TL_RANDOM, a->tl_random);
        return true;
    case LYNRA_TIMER_WIPING_RELAY:
        DIAG_ADD(parameters, TON_MS, a->t_ms);
        DIAG_ADD(parameters, VIRTUAL_START, a->virtual_start);
        return true;
    case LYNRA_TIMER_EDGE_WIPING_RELAY:
        DIAG_ADD(parameters, TH_MS, a->th_ms);
        DIAG_ADD(parameters, TL_MS, a->tl_ms);
        DIAG_ADD(parameters, PULSE_COUNT, a->n);
        DIAG_ADD(parameters, TH_RANDOM, a->th_random);
        DIAG_ADD(parameters, TL_RANDOM, a->tl_random);
        DIAG_ADD(parameters, RESET_INPUT_INDEX, a->reset_input_index);
        DIAG_ADD(parameters, REPEAT, a->repeat);
        DIAG_ADD(parameters, RETRIGGER, a->retrigger);
        DIAG_ADD(parameters, VIRTUAL_START, a->virtual_start);
        return true;
    case LYNRA_TIMER_ASYNC_PULSE:
        DIAG_ADD(parameters, TH_MS, a->th_ms);
        DIAG_ADD(parameters, TL_MS, a->tl_ms);
        DIAG_ADD(parameters, VIRTUAL_START, a->virtual_start);
        return true;
    case LYNRA_TIMER_RANDOM_GENERATOR:
        DIAG_ADD(parameters, TH_MS, a->th_ms);
        DIAG_ADD(parameters, TL_MS, a->tl_ms);
        DIAG_ADD(parameters, VIRTUAL_START, a->virtual_start);
        return true;
    case LYNRA_TIMER_STAIRWAY:
        DIAG_ADD(parameters, TON_MS, a->t_ms);
        DIAG_ADD(parameters, WARNING_BEFORE_MS, a->warning_before_ms);
        DIAG_ADD(parameters, WARNING_OFF_MS, a->warning_off_ms);
        DIAG_ADD(parameters, RESET_INPUT_INDEX, a->reset_input_index);
        DIAG_ADD(parameters, RETRIGGER, a->retrigger);
        return true;
    case LYNRA_TIMER_MULTI_FUNCTION:
        DIAG_ADD(parameters, TON_MS, a->t_ms);
        DIAG_ADD(parameters, TL_MS, a->tl_ms);
        DIAG_ADD(parameters, WARNING_BEFORE_MS, a->warning_before_ms);
        DIAG_ADD(parameters, WARNING_OFF_MS, a->warning_off_ms);
        return true;
    case LYNRA_TIMER_STOPWATCH:
        DIAG_ADD(parameters, TON_MS, a->t_ms);
        DIAG_ADD(parameters, VIRTUAL_START, a->virtual_start);
        DIAG_ADD(parameters, STOPWATCH_TIME_BASE, a->stopwatch_time_base);
        DIAG_ADD(parameters, RESET_INPUT_INDEX, a->reset_input_index);
        return true;
    case LYNRA_COUNTER_UP_DOWN:
        DIAG_ADD(parameters, COUNTER_INPUT_INDEX, a->counter_input_index);
        DIAG_ADD(parameters, DIRECTION_INPUT_INDEX, a->direction_input_index);
        DIAG_ADD(parameters, RESET_INPUT_INDEX, a->reset_input_index);
        DIAG_ADD(parameters, COUNTER_START_VALUE, a->counter_start_value);
        DIAG_ADD(parameters, COUNTER_ON, a->counter_on);
        DIAG_ADD(parameters, COUNTER_OFF, a->counter_off);
        return true;
    case LYNRA_COUNTER_HOURS:
        DIAG_ADD(parameters, HOURS_ENABLE_INPUT_INDEX, a->hours_enable_input_index);
        DIAG_ADD(parameters, RESET_INPUT_INDEX, a->reset_input_index);
        DIAG_ADD(parameters, HOURS_RESET_ALL_INPUT_INDEX, a->hours_reset_all_input_index);
        DIAG_ADD(parameters, HOURS_TARGET_MS, diag_u64(a->hours_target_ms));
        return true;
    case LYNRA_THRESHOLD_TRIGGER:
        DIAG_ADD(parameters, THRESHOLD_INPUT_INDEX, a->threshold_input_index);
        DIAG_ADD(parameters, THRESHOLD_GATE_MS, a->threshold_gate_ms);
        DIAG_ADD(parameters, THRESHOLD_ON, a->threshold_on);
        DIAG_ADD(parameters, THRESHOLD_OFF, a->threshold_off);
        return true;
    case LYNRA_CMD_WAIT:
        DIAG_ADD(parameters, TON_MS, a->t_ms);
        return true;
    case LYNRA_CMD_FOLLOW:
    case LYNRA_CMD_SET:
    case LYNRA_CMD_RESET:
        return true;
    default: return false;
    }
}

bool lynra_plc_get_values(const LynraPlcEngine *e, size_t ri, size_t ai,
                          LynraValues *values) {
    if (!e || !e->in_use || !values || ri >= e->count ||
        ai >= e->rules[ri].action_count) return false;
    const LynraAction *a = &e->rules[ri].actions[ai];
    const TimerState *s = &e->timers[ri][ai];
    uint64_t elapsed = 0;
    values->count = 0;
    if (output_sequence(&e->rules[ri]) && has_wait(&e->rules[ri])) {
        LynraExecutionState state;
        if (!lynra_plc_get_action_state(e, ri, ai, &state)) return false;
        DIAG_ADD(values, EXECUTION_STATE, state);
        if (a->type == LYNRA_CMD_WAIT) {
            uint64_t passed = state == LYNRA_EXEC_COMPLETED ? a->t_ms :
                state == LYNRA_EXEC_RUNNING && e->cmd_waiting[ri] ?
                e->last_scan - e->cmd_wait_at[ri] : 0;
            if (passed > a->t_ms) passed = a->t_ms;
            DIAG_ADD(values, ELAPSED_MS, diag_u64(passed));
            DIAG_ADD(values, REMAINING_MS, a->t_ms - passed);
        } else {
            DIAG_ADD(values, OUTPUT_STATE, (e->outputs & target_mask(a->output_index)) != 0);
        }
        return true;
    }

    if (s->started && e->has_last_scan && e->last_scan >= s->started_at)
        elapsed = e->last_scan - s->started_at;
    switch (a->type) {
    case LYNRA_TIMER_ON_OFF_DELAY:
        DIAG_ADD(values, ELAPSED_MS, diag_u64(elapsed));
        break;
    case LYNRA_TIMER_STOPWATCH: {
        uint64_t total = s->elapsed_ms;
        if (s->started && e->has_last_scan)
            total = UINT64_MAX - total < elapsed ? UINT64_MAX : total + elapsed;
        DIAG_ADD(values, ELAPSED_MS, diag_u64(total));
        break;
    }
    case LYNRA_TIMER_WIPING_RELAY:
    case LYNRA_TIMER_EDGE_WIPING_RELAY:
    case LYNRA_TIMER_ASYNC_PULSE:
    case LYNRA_TIMER_STAIRWAY:
    case LYNRA_TIMER_MULTI_FUNCTION:
        DIAG_ADD(values, ELAPSED_MS, diag_u64(elapsed));
        break;
    case LYNRA_TIMER_RANDOM_GENERATOR:
        DIAG_ADD(values, RANDOM_PENDING, s->random_pending);
        DIAG_ADD(values, REMAINING_MS,
                 s->random_pending && e->has_last_scan && s->random_due_ms > e->last_scan
                 ? diag_u64(s->random_due_ms - e->last_scan) : 0);
        break;
    case LYNRA_COUNTER_UP_DOWN:
        DIAG_ADD(values, COUNTER_VALUE, s->counter_value);
        break;
    case LYNRA_COUNTER_HOURS:
        DIAG_ADD(values, HOURS_ELAPSED_MS, diag_u64(s->hours_elapsed_ms));
        DIAG_ADD(values, HOURS_TOTAL_MS, diag_u64(s->hours_total_ms));
        break;
    case LYNRA_THRESHOLD_TRIGGER:
        DIAG_ADD(values, THRESHOLD_LAST_COUNT, s->threshold_last_count);
        DIAG_ADD(values, PULSE_COUNT, s->threshold_count);
        break;
    case LYNRA_CMD_WAIT:
    case LYNRA_CMD_FOLLOW:
    case LYNRA_CMD_SET:
    case LYNRA_CMD_RESET:
        DIAG_ADD(values, EXECUTION_STATE, e->cmd_running[ri] ? LYNRA_EXEC_RUNNING :
                 e->cmd_pc[ri] >= e->rules[ri].action_count ? LYNRA_EXEC_COMPLETED : LYNRA_EXEC_IDLE);
        return true;
    default: return false;
    }
    DIAG_ADD(values, EXECUTION_STATE, s->execution_state);
    /* This is the aggregate logical target bit, not a per-action arbitration result. */
    DIAG_ADD(values, OUTPUT_STATE, (e->outputs & target_mask(a->output_index)) != 0);
    if (a->type == LYNRA_TIMER_MULTI_FUNCTION)
        DIAG_ADD(values, MULTI_PERMANENT, s->multi_permanent);
    return true;
}
#undef DIAG_ADD

bool lynra_plc_get_field(
    const LynraPlcEngine *e,
    size_t rule_index,
    size_t action_index,
    LynraFieldId field,
    LynraFieldValue *value)
{
    if (!e || !e->in_use || !value ||
        rule_index >= e->count)
        return false;

    const LynraRule *r = &e->rules[rule_index];

    if (action_index >= r->action_count)
        return false;

    const LynraAction *a = &r->actions[action_index];
    switch (field) {
			case LYNRA_FIELD_INPUT:
    if (r->condition_count != 1 || (r->conditions[0].input_index == LYNRA_PLC_RTC_INPUT ||
       r->conditions[0].input_index == LYNRA_PLC_ANALOG_INPUT))
        return false;

    *value = r->conditions[0].input_index;
    return true;

case LYNRA_FIELD_TRIGGER_MODE:
    if (r->condition_count != 1)
        return false;

    *value = r->conditions[0].trigger;
    return true;
        case LYNRA_FIELD_OUTPUT:
            if (!a->output_index) return false;
            *value = (e->outputs & target_mask(a->output_index)) != 0;
            return true;

        default:
            return false;
    }
}
bool lynra_plc_set_field(LynraPlcEngine *e, size_t ri, size_t ai,
                         LynraFieldId field, LynraFieldValue value) {
    if (!e || !e->in_use || ri >= e->count || ai >= e->rules[ri].action_count)
        return false;
    LynraAction *a = &e->rules[ri].actions[ai];
    LynraAction next = *a;
    switch (field) {
    case LYNRA_FIELD_VIRTUAL_START:
        if (value && ((e->rtc_rule_mask | e->analog_rule_mask) & (UINT32_C(1) << ri))) return false;
        if ((a->type < LYNRA_TIMER_WIPING_RELAY ||
             (a->type > LYNRA_TIMER_RANDOM_GENERATOR && a->type != LYNRA_TIMER_STOPWATCH)) || value < 0 || value > 1) return false;
        next.virtual_start = (uint8_t)value;
        break;
    case LYNRA_FIELD_TON_MS:
        if ((a->type != LYNRA_TIMER_WIPING_RELAY && a->type != LYNRA_TIMER_STAIRWAY && a->type != LYNRA_TIMER_MULTI_FUNCTION && a->type != LYNRA_TIMER_STOPWATCH) || value < 0 || value > UINT32_MAX) return false;
        next.t_ms = (uint32_t)value;
        break;
    case LYNRA_FIELD_TH_MS:
        if ((a->type != LYNRA_TIMER_ON_OFF_DELAY && a->type != LYNRA_TIMER_EDGE_WIPING_RELAY && a->type != LYNRA_TIMER_ASYNC_PULSE && a->type != LYNRA_TIMER_RANDOM_GENERATOR) || value < 0 || value > UINT32_MAX) return false;
        next.th_ms = (uint32_t)value;
        break;
    case LYNRA_FIELD_TL_MS:
        if ((a->type != LYNRA_TIMER_ON_OFF_DELAY && a->type != LYNRA_TIMER_EDGE_WIPING_RELAY && a->type != LYNRA_TIMER_ASYNC_PULSE && a->type != LYNRA_TIMER_RANDOM_GENERATOR && a->type != LYNRA_TIMER_MULTI_FUNCTION) || value < 0 || value > UINT32_MAX) return false;
        next.tl_ms = (uint32_t)value;
        break;
    case LYNRA_FIELD_TH_RANDOM:
        if ((a->type != LYNRA_TIMER_ON_OFF_DELAY && a->type != LYNRA_TIMER_EDGE_WIPING_RELAY) || value < 0 || value > 1) return false;
        next.th_random = (uint8_t)value;
        break;
    case LYNRA_FIELD_TL_RANDOM:
        if ((a->type != LYNRA_TIMER_ON_OFF_DELAY && a->type != LYNRA_TIMER_EDGE_WIPING_RELAY) || value < 0 || value > 1) return false;
        next.tl_random = (uint8_t)value;
        break;
    case LYNRA_FIELD_PULSE_COUNT:
        if ((a->type != LYNRA_TIMER_EDGE_WIPING_RELAY) || value < 0 || value > 255) return false;
        next.n = (uint8_t)value;
        break;
    case LYNRA_FIELD_WARNING_BEFORE_MS:
        if ((a->type != LYNRA_TIMER_STAIRWAY && a->type != LYNRA_TIMER_MULTI_FUNCTION) || value < 0 || value > UINT32_MAX) return false;
        next.warning_before_ms = (uint32_t)value;
        break;
    case LYNRA_FIELD_WARNING_OFF_MS:
        if ((a->type != LYNRA_TIMER_STAIRWAY && a->type != LYNRA_TIMER_MULTI_FUNCTION) || value < 0 || value > UINT32_MAX) return false;
        next.warning_off_ms = (uint32_t)value;
        break;
    case LYNRA_FIELD_REPEAT:
        if ((a->type != LYNRA_TIMER_EDGE_WIPING_RELAY) || value < 0 || value > 255) return false;
        next.repeat = (uint8_t)value;
        break;
    case LYNRA_FIELD_RETRIGGER:
        if ((a->type != LYNRA_TIMER_ON_OFF_DELAY && a->type != LYNRA_TIMER_EDGE_WIPING_RELAY && a->type != LYNRA_TIMER_STAIRWAY) || value < 0 || value > 255) return false;
        next.retrigger = (uint8_t)value;
        break;
    case LYNRA_FIELD_STOPWATCH_TIME_BASE:
        if ((a->type != LYNRA_TIMER_STOPWATCH) || value < 0 || value > 255) return false;
        next.stopwatch_time_base = (uint8_t)value;
        break;
    case LYNRA_FIELD_COUNTER_START_VALUE:
        if ((a->type != LYNRA_COUNTER_UP_DOWN) || value < INT32_MIN || value > INT32_MAX) return false;
        next.counter_start_value = (int32_t)value;
        break;
    case LYNRA_FIELD_COUNTER_ON:
        if ((a->type != LYNRA_COUNTER_UP_DOWN) || value < INT32_MIN || value > INT32_MAX) return false;
        next.counter_on = (int32_t)value;
        break;
    case LYNRA_FIELD_COUNTER_OFF:
        if ((a->type != LYNRA_COUNTER_UP_DOWN) || value < INT32_MIN || value > INT32_MAX) return false;
        next.counter_off = (int32_t)value;
        break;
    case LYNRA_FIELD_HOURS_TARGET_MS:
        if ((a->type != LYNRA_COUNTER_HOURS) || value < 0 || value > INT64_MAX) return false;
        next.hours_target_ms = (uint64_t)value;
        break;
    case LYNRA_FIELD_THRESHOLD_GATE_MS:
        if ((a->type != LYNRA_THRESHOLD_TRIGGER) || value < 0 || value > UINT32_MAX) return false;
        next.threshold_gate_ms = (uint32_t)value;
        break;
    case LYNRA_FIELD_THRESHOLD_ON:
        if ((a->type != LYNRA_THRESHOLD_TRIGGER) || value < 0 || value > UINT32_MAX) return false;
        next.threshold_on = (uint32_t)value;
        break;
    case LYNRA_FIELD_THRESHOLD_OFF:
        if ((a->type != LYNRA_THRESHOLD_TRIGGER) || value < 0 || value > UINT32_MAX) return false;
        next.threshold_off = (uint32_t)value;
        break;
    default: return false; /* Wiring, live values and unknown IDs are immutable. */
    }
    /* Validate cross-parameter constraints before committing the update. */
    switch (next.type) {
    case LYNRA_TIMER_EDGE_WIPING_RELAY:
        if (!next.n || !next.th_ms || !next.tl_ms || next.repeat > 1 || next.retrigger > 1) return false;
        break;
    case LYNRA_TIMER_ASYNC_PULSE:
        if (!next.th_ms || !next.tl_ms) return false;
        break;
    case LYNRA_TIMER_STAIRWAY:
        if (!next.t_ms || next.warning_before_ms > next.t_ms ||
            next.warning_off_ms > next.warning_before_ms || next.retrigger > 1) return false;
        break;
    case LYNRA_TIMER_MULTI_FUNCTION:
        if (!next.t_ms || !next.tl_ms || next.warning_before_ms > next.t_ms ||
            next.warning_off_ms > next.warning_before_ms) return false;
        break;
    case LYNRA_TIMER_STOPWATCH:
        if (next.stopwatch_time_base > 2) return false;
        break;
    case LYNRA_THRESHOLD_TRIGGER:
        if (next.threshold_gate_ms < 1000 || next.threshold_gate_ms > 100000 ||
            next.threshold_on > 9999 || next.threshold_off > 9999) return false;
        break;
    default: break;
    }
    *a = next;
    return true;
}
bool lynra_plc_set_parameter(
    LynraPlcEngine *e,
    size_t rule_index,
    size_t action_index,
    LynraFieldId parameter,
    LynraFieldValue value)
{
    return lynra_plc_set_field(
        e, rule_index, action_index, parameter, value);
}