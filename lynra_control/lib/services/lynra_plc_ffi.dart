import 'dart:io';
import 'dart:ffi';
import 'package:ffi/ffi.dart';

final class LynraCondition extends Struct {
  @Uint8()
  external int inputIndex;

  @Int32()
  external int trigger;
}

final class LynraAction extends Struct {
  @Int32()
  external int type;

  @Uint8()
  external int outputIndex;

  @Uint8()
  external int followInputIndex;

  @Uint32()
  external int tMs;

  @Uint32()
  external int thMs;

  @Uint32()
  external int tlMs;

  @Uint32()
  external int warningBeforeMs;

  @Uint32()
  external int warningOffMs;

  @Uint8()
  external int n;

  @Uint8()
  external int thRandom;

  @Uint8()
  external int tlRandom;

  @Uint8()
  external int stopwatchTimeBase;

  @Uint8()
  external int resetInputIndex;
	
	@Uint8()
	external int repeat;
	
	@Uint8()
	external int retrigger;
	
	@Uint8()
	external int counterInputIndex;

	@Uint8()
	external int directionInputIndex;

	@Int32()
	external int counterStartValue;

	@Int32()
	external int counterOn;

	@Int32()
	external int counterOff;
	
	@Uint8()
	external int hoursEnableInputIndex;

	@Uint8()
	external int hoursResetAllInputIndex;

	@Uint64()
	external int hoursTargetMs;
	
	@Uint8()
external int thresholdInputIndex;

@Uint32()
external int thresholdGateMs;

@Uint32()
external int thresholdOn;

@Uint32()
external int thresholdOff;

  @Uint8()
  external int virtualStart;
}

final class LynraExprToken extends Struct {
  @Int32()
  external int op;

  @Uint8()
  external int conditionIndex;
}


final class LynraRule extends Struct {
  @Uint32()
  external int id;

  @Int32()
  external int logicOperator;

  @Int32()
  external int runPolicy;

  @Uint8()
  external int conditionCount;

  @Array(4)
  external Array<LynraCondition> conditions;

  @Uint8()
  external int expressionCount;

  @Array(16)
  external Array<LynraExprToken> expression;

  @Uint8()
  external int actionCount;

  @Array(8)
  external Array<LynraAction> actions;
}

// RTC structs mirror lynra_rtc_conditions.h and lynra_PLC_engine.h.
// No changes to LynraRule / LynraCondition, so the legacy ABI is preserved.
final class LynraRtcDateNative extends Struct {
  @Uint16()
  external int year;
  @Uint8()
  external int month;
  @Uint8()
  external int day;
}
final class LynraRtcNowNative extends Struct {
  external LynraRtcDateNative date;
  @Uint32()
  external int secondOfDay;
  @Bool()
  external bool valid;
}
final class LynraRtcWeeklyNative extends Struct {
  @Uint8()
  external int weekdays;
  @Uint32()
  external int startSecond;
  @Uint32()
  external int endSecond;
}
final class LynraRtcCalendarNative extends Struct {
  @Int32()
  external int mode;
  external LynraRtcDateNative start;
  external LynraRtcDateNative end;
}
final class LynraRtcEndpointNative extends Struct {
  @Int32()
  external int reference;
  @Int32()
  external int seconds;
}
final class LynraRtcAstronomicalNative extends Struct {
  @Uint8()
  external int weekdays;
  external LynraRtcEndpointNative start;
  external LynraRtcEndpointNative end;
}
final class LynraRtcConfigNative extends Union {
  external LynraRtcWeeklyNative weekly;
  external LynraRtcCalendarNative calendar;
  external LynraRtcAstronomicalNative astronomical;
}
final class LynraRtcBindingNative extends Struct {
  @Uint8()
  external int ruleIndex;
  @Uint8()
  external int conditionIndex;
  @Int32()
  external int type;
  external LynraRtcConfigNative config;
}
final class LynraRtcLocationNative extends Struct {
  @Double()
  external double latitude;
  @Double()
  external double longitude;
  @Int16()
  external int offsetMinutes;
  @Bool()
  external bool valid;
}
final class LynraRtcSolarTimesNative extends Struct {
  @Int32()
  external int sunrise;
  @Int32()
  external int sunset;
}

final class LynraAnalogBindingNative extends Struct {
  @Uint8() external int ruleIndex;
  @Uint8() external int conditionIndex;
  @Uint8() external int channel;
  @Uint8() external int op;
  @Int64() external int low;
  @Int64() external int high;
  @Int64() external int hysteresis;
}
final class LynraAnalogFrameNative extends Struct {
  @Uint32() external int validMask;
  @Array(8) external Array<Int64> values;
}

class LynraPlcFfi {
  late final _scaleAnalog = _library.lookupFunction<
      Bool Function(Uint8, Int32, Int64, Int64, Pointer<Int64>),
      bool Function(int, int, int, int, Pointer<Int64>)>('lynra_analog_scale_raw');

  int? scaleAnalogRaw(int type, int raw, int low, int high) {
    if (raw < -2147483648 || raw > 2147483647) return null;
    final output = calloc<Int64>();
    try {
      if (!_scaleAnalog(type, raw, low, high, output)) return null;
      return output.value;
    } finally {
      calloc.free(output);
    }
  }

  late final _loadEx = _library.lookupFunction<
      Bool Function(Pointer<Void>, Pointer<LynraRule>, IntPtr, Pointer<LynraRtcBindingNative>, IntPtr, Pointer<LynraAnalogBindingNative>, IntPtr),
      bool Function(Pointer<Void>, Pointer<LynraRule>, int, Pointer<LynraRtcBindingNative>, int, Pointer<LynraAnalogBindingNative>, int)>('lynra_plc_load_rules_ex');
  bool loadRulesEx(Pointer<Void> e, Pointer<LynraRule> r, int n, Pointer<LynraRtcBindingNative> rtc, int nr, Pointer<LynraAnalogBindingNative> analog, int na) =>
      _loadEx(e,r,n,rtc,nr,analog,na);
  late final _scanEx = _library.lookupFunction<
      Bool Function(Pointer<Void>, Uint64, Uint32, Pointer<LynraRtcNowNative>, Pointer<LynraRtcLocationNative>, Pointer<LynraAnalogFrameNative>),
      bool Function(Pointer<Void>, int, int, Pointer<LynraRtcNowNative>, Pointer<LynraRtcLocationNative>, Pointer<LynraAnalogFrameNative>)>('lynra_plc_scan_ex');
  bool scanEx(Pointer<Void> e, int ms, int inputs, Pointer<LynraRtcNowNative> rtc, Pointer<LynraRtcLocationNative> loc, Pointer<LynraAnalogFrameNative> frame) =>
      _scanEx(e,ms,inputs,rtc,loc,frame);
  late final _analogFault = _library.lookupFunction<Uint32 Function(Pointer<Void>), int Function(Pointer<Void>)>('lynra_plc_get_analog_fault_mask');
  int analogFaultMask(Pointer<Void> e) => _analogFault(e);

  late final DynamicLibrary _library;

  LynraPlcFfi() {
  _library = DynamicLibrary.open(
    Platform.isWindows
        ? 'liblynra_PLC_engine.dll'
        : 'liblynra_PLC_engine.so',
  );
}
	
	
Pointer<Void> createEngine() {
  final create = _library.lookupFunction<
      Pointer<Void> Function(),
      Pointer<Void> Function()
  >('lynra_plc_create');

  return create();
}

void destroyEngine(Pointer<Void> engine) {
  final destroy = _library.lookupFunction<
      Void Function(Pointer<Void>),
      void Function(Pointer<Void>)
  >('lynra_plc_destroy');

  destroy(engine);
}

bool signalStartup(Pointer<Void> engine) {
  final signal = _library.lookupFunction<
      Bool Function(Pointer<Void>),
      bool Function(Pointer<Void>)
  >('lynra_plc_signal_startup');
  return signal(engine);
}

bool scan(
  Pointer<Void> engine,
  int nowMs,
  int inputMask,
) {
  final nativeScan = _library.lookupFunction<
      Uint8 Function(Pointer<Void>, Uint64, Uint32),
      int Function(Pointer<Void>, int, int)
  >('lynra_plc_scan');

  return nativeScan(engine, nowMs, inputMask) != 0;
}

int getOutputs(Pointer<Void> engine) {
  final nativeGetOutputs = _library.lookupFunction<
      Uint32 Function(Pointer<Void>),
      int Function(Pointer<Void>)
  >('lynra_plc_get_outputs');

  return nativeGetOutputs(engine);
}
int getMarkers(Pointer<Void> engine) {
  final get = _library.lookupFunction<
      Uint32 Function(Pointer<Void>),
      int Function(Pointer<Void>)>('lynra_plc_get_markers');
  return get(engine);
}
int? getCounter(
  Pointer<Void> engine,
  int ruleIndex,
  int actionIndex,
) {
  final nativeGetCounter = _library.lookupFunction<
      Uint8 Function(Pointer<Void>, IntPtr, IntPtr, Pointer<Int32>),
      int Function(Pointer<Void>, int, int, Pointer<Int32>)
  >('lynra_plc_get_counter');

  final value = calloc<Int32>();

  try {
    final ok = nativeGetCounter(
      engine,
      ruleIndex,
      actionIndex,
      value,
    );

    return ok != 0 ? value.value : null;
  } finally {
    calloc.free(value);
  }
}
({int cv, int total})? getHours(
  Pointer<Void> engine,
  int ruleIndex,
  int actionIndex,
) {
  final nativeGetHours = _library.lookupFunction<
      Uint8 Function(
        Pointer<Void>, IntPtr, IntPtr,
        Pointer<Uint64>, Pointer<Uint64>),
      int Function(
        Pointer<Void>, int, int,
        Pointer<Uint64>, Pointer<Uint64>)
  >('lynra_plc_get_hours');

  final cv = calloc<Uint64>();
  final total = calloc<Uint64>();

  try {
    final ok = nativeGetHours(
      engine, ruleIndex, actionIndex, cv, total,
    );

    return ok != 0
        ? (cv: cv.value, total: total.value)
        : null;
  } finally {
    calloc.free(cv);
    calloc.free(total);
  }
}
int? getThreshold(
  Pointer<Void> engine,
  int ruleIndex,
  int actionIndex,
) {
  final nativeGetThreshold = _library.lookupFunction<
      Uint8 Function(Pointer<Void>, IntPtr, IntPtr, Pointer<Uint32>),
      int Function(Pointer<Void>, int, int, Pointer<Uint32>)
  >('lynra_plc_get_threshold');

  final count = calloc<Uint32>();

  try {
    final ok = nativeGetThreshold(
      engine, ruleIndex, actionIndex, count,
    );
    return ok != 0 ? count.value : null;
  } finally {
    calloc.free(count);
  }
}
bool loadRules(
  Pointer<Void> engine,
  Pointer<LynraRule> rules,
  int ruleCount,
) {
  final nativeLoadRules = _library.lookupFunction<
      Uint8 Function(Pointer<Void>, Pointer<LynraRule>, IntPtr),
      int Function(Pointer<Void>, Pointer<LynraRule>, int)
  >('lynra_plc_load_rules');

  return nativeLoadRules(engine, rules, ruleCount) != 0;
}



// These symbols are looked up only when an RTC program is opened.
bool loadRulesRtc(Pointer<Void> engine, Pointer<LynraRule> rules, int count,
    Pointer<LynraRtcBindingNative> bindings, int bindingCount) {
  final load = _library.lookupFunction<
      Bool Function(Pointer<Void>, Pointer<LynraRule>, IntPtr,
          Pointer<LynraRtcBindingNative>, IntPtr),
      bool Function(Pointer<Void>, Pointer<LynraRule>, int,
          Pointer<LynraRtcBindingNative>, int)>('lynra_plc_load_rules_rtc');
  return load(engine, rules, count, bindings, bindingCount);
}

late final _scanRtc = _library.lookupFunction<
    Bool Function(Pointer<Void>, Uint64, Uint32,
        Pointer<LynraRtcNowNative>, Pointer<LynraRtcLocationNative>),
    bool Function(Pointer<Void>, int, int,
        Pointer<LynraRtcNowNative>, Pointer<LynraRtcLocationNative>)>(
    'lynra_plc_scan_rtc');

bool scanRtc(Pointer<Void> engine, int nowMs, int inputs,
    Pointer<LynraRtcNowNative> now, Pointer<LynraRtcLocationNative> location) =>
    _scanRtc(engine, nowMs, inputs, now, location);

late final _rtcFaultMask = _library.lookupFunction<
    Uint32 Function(Pointer<Void>), int Function(Pointer<Void>)>(
    'lynra_plc_get_rtc_fault_mask');

int rtcFaultMask(Pointer<Void> engine) => _rtcFaultMask(engine);

({int sunrise, int sunset})? solarTimes(Pointer<LynraRtcLocationNative> location,
    DateTime civil) {
  final calculate = _library.lookupFunction<
      Int32 Function(Pointer<LynraRtcLocationNative>, LynraRtcDateNative,
          Pointer<LynraRtcSolarTimesNative>),
      int Function(Pointer<LynraRtcLocationNative>, LynraRtcDateNative,
          Pointer<LynraRtcSolarTimesNative>)>('lynra_rtc_solar_times');
  final date = calloc<LynraRtcDateNative>();
  final result = calloc<LynraRtcSolarTimesNative>();
  try {
    date.ref.year = civil.year;
    date.ref.month = civil.month;
    date.ref.day = civil.day;
    if (calculate(location, date.ref, result) != 1) return null;
    return (sunrise: result.ref.sunrise, sunset: result.ref.sunset);
  } finally {
    calloc.free(date);
    calloc.free(result);
  }
}

void printStructSizes() {
  print('Condition: ${sizeOf<LynraCondition>()}');
  print('Action: ${sizeOf<LynraAction>()}');
  print('Rule: ${sizeOf<LynraRule>()}');
}


}
