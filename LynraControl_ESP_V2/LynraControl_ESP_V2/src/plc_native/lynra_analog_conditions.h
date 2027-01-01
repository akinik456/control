#ifndef LYNRA_ANALOG_CONDITIONS_H
#define LYNRA_ANALOG_CONDITIONS_H
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Signed engineering units * 1,000,000 (up to six decimal places).
   Bound leaves room for threshold +/- hysteresis and exact JSON integers.
   Eight logical channels, independent of actual device capabilities. */
#define LYNRA_ANALOG_SCALE INT64_C(1000000)
#define LYNRA_ANALOG_LIMIT INT64_C(1000000000000000)
#define LYNRA_PLC_MAX_ANALOG_INPUTS 8

typedef enum {
 LYNRA_ANALOG_0_10V = 0,
 LYNRA_ANALOG_4_20MA = 1
} LynraAnalogInputType;

typedef enum {
 LYNRA_ANALOG_GE = 0, /* x >= low */
 LYNRA_ANALOG_GT = 1, /* x > low */
 LYNRA_ANALOG_LE = 2, /* x <= low */
 LYNRA_ANALOG_LT = 3, /* x < low */
 LYNRA_ANALOG_BETWEEN = 4, /* low <= x <= high */
 LYNRA_ANALOG_OUTSIDE = 5 /* x < low || x > high */
} LynraAnalogOperator;

/* Marker and binding are separate, just like RTC. A number is 1-based.
   Low is threshold for GE/GT/LE/LT, high must be zero for these.
   All values in engineering micro-units. Hysteresis is non-negative. */
typedef struct {
 uint8_t rule_index, condition_index, channel, op;
 int64_t low, high, hysteresis;
} LynraAnalogBinding;

typedef struct {
 uint32_t valid_mask; /* bit n: A(n+1) valid, acquisition decides this */
 int64_t values[LYNRA_PLC_MAX_ANALOG_INPUTS];
} LynraAnalogFrame;

bool lynra_analog_binding_valid(const LynraAnalogBinding *binding);
/* Nominal-span scaling: raw is microvolts for voltage, microamps for current.
   No clipping or extrapolation. Calibration, tolerance, filtering and
   signal quality are the acquisition layer's responsibility. Reverse scales
   and negative engineering values are supported. */
bool lynra_analog_scale_raw(uint8_t input_type, int32_t raw,
   int64_t engineering_min, int64_t engineering_max, int64_t *out);
/* Evaluate with a per-condition previous latch. Invalid sample/config is
   reported separately, never interpreted as false or inverted to true.
   On invalid: *active=false. */
bool lynra_analog_compare(const LynraAnalogBinding *binding,
    const LynraAnalogFrame *frame, bool previous, bool *active);
#ifdef __cplusplus
}
#endif
#endif
