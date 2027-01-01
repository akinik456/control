#include "lynra_analog_conditions.h"

static bool bounded(int64_t x) {
 return x >= -LYNRA_ANALOG_LIMIT && x <= LYNRA_ANALOG_LIMIT;
}
bool lynra_analog_binding_valid(const LynraAnalogBinding *b) {
 if (!b || b->channel == 0 || b->channel > LYNRA_PLC_MAX_ANALOG_INPUTS ||
     b->op > LYNRA_ANALOG_OUTSIDE || !bounded(b->low) || !bounded(b->high) ||
     b->hysteresis < 0 || b->hysteresis > LYNRA_ANALOG_LIMIT) return false;
 if (b->op < LYNRA_ANALOG_BETWEEN) return b->high == 0 && bounded(b->low + b->hysteresis)
     && bounded(b->low - b->hysteresis);
 if (b->high <= b->low) return false;
 if (b->op == LYNRA_ANALOG_BETWEEN)
     return bounded(b->low-b->hysteresis) && bounded(b->high+b->hysteresis);
 return b->hysteresis <= (b->high-b->low)/2;
}
bool lynra_analog_scale_raw(uint8_t type, int32_t raw, int64_t lo, int64_t hi, int64_t *out) {
 if (!out || !bounded(lo) || !bounded(hi) || lo == hi) return false;
 int32_t begin, end;
 if (type == LYNRA_ANALOG_0_10V) { begin=0; end=10000000; }
 else if (type == LYNRA_ANALOG_4_20MA) { begin=4000; end=20000; }
 else return false;
 if (raw < begin || raw > end) return false;
 int64_t n = raw-begin, d = end-begin, delta=hi-lo;
 // Exact integer math without multiplying two large operands.
 int64_t remainder=(delta%d)*n;
 int64_t rounded=remainder>=0 ? (remainder+d/2)/d : (remainder-d/2)/d;
 *out=lo+(delta/d)*n+rounded;
 return true;
}
bool lynra_analog_compare(const LynraAnalogBinding *b, const LynraAnalogFrame *frame,
    bool previous, bool *active) {
 if (!active) return false;
 *active=false;
 if (!lynra_analog_binding_valid(b) || !frame ||
     !(frame->valid_mask & (UINT32_C(1) << (b->channel-1)))) return false;
 const int64_t x=frame->values[b->channel-1], h=b->hysteresis;
 if (!bounded(x)) return false;
 const bool latched=previous && h>0;
 switch (b->op) {
  case LYNRA_ANALOG_GE: *active=latched ? x>b->low-h : x>=b->low;break;
  case LYNRA_ANALOG_GT: *active=latched ? x>b->low-h : x>b->low;break;
  case LYNRA_ANALOG_LE: *active=latched ? x<b->low+h : x<=b->low;break;
  case LYNRA_ANALOG_LT: *active=latched ? x<b->low+h : x<b->low;break;
  case LYNRA_ANALOG_BETWEEN:
   *active=latched ? (x>b->low-h && x<b->high+h) : (x>=b->low && x<=b->high);break;
  case LYNRA_ANALOG_OUTSIDE:
   *active=latched ? (x<b->low+h || x>b->high-h) : (x<b->low || x>b->high);break;
  default: return false;
 }
 return true;
}
