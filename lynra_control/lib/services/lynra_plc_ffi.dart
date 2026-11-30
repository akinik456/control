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

  @Array(8)
  external Array<LynraCondition> conditions;

  @Uint8()
  external int expressionCount;

  @Array(32)
  external Array<LynraExprToken> expression;

  @Uint8()
  external int actionCount;

  @Array(16)
  external Array<LynraAction> actions;
}

class LynraPlcFfi {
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



void printStructSizes() {
  print('Condition: ${sizeOf<LynraCondition>()}');
  print('Action: ${sizeOf<LynraAction>()}');
  print('Rule: ${sizeOf<LynraRule>()}');
}


}
