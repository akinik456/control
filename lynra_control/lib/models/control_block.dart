// Unified EGER-ISE PLC program model.
// This first revision preserves the current editor API; execution comes next.

import 'rtc_condition.dart';
import 'analog_condition.dart';

class ControlProgramLimits {
  static const maxRules = 32;
  static const maxActions = 8;
  static const maxConditions = 4;
  static const maxExpressionTokens = 16;
}

enum LogicOperator {
  and,
  or,
  xor,
  nand,
  nor,
  not,
}

enum OutputBehavior { followCondition, latch }

enum ControlActionType {
  setOutput, delay, setLatch, resetLatch, toggleOutput, blinkOutput,
  stairwayOutput, multiSwitchOutput, stopwatchOutput,
  onDelay, offDelay, onOffDelay, retentiveOnDelay, wipingRelay,
  edgeWipingRelay, asynchronousPulse, randomGenerator,
  stairwayTimer, multipleFunctionTimer, stopwatchTimer, upDownCounter, hoursCounter, thresholdTrigger,
}

/// How a rule is evaluated.
enum RuleRunPolicy { once, repeat }

// Legacy execution mode retained for reading older saved programs.
enum RuleExecutionMode {
  /// Evaluate while the condition is true, on each PLC scan.
  continuous,
  /// Start an independent action sequence on a false -> true transition.
  triggered,
}

/// What happens when a running triggered rule is triggered again.
enum RetriggerBehavior { ignore, restart }

/// What happens when the condition becomes false during a running sequence.
enum ConditionLostBehavior { continueRunning, cancel }

/// Input level or transition required by a condition.
enum ConditionTrigger { highLevel, lowLevel, risingEdge, fallingEdge }

class InputCondition {
  static const int startupInputIndex = 33;
  static const int rtcInputIndex = 34;
  bool get isRtc => inputIndex == rtcInputIndex;
  RtcCondition? rtc;
  static const int analogInputIndex = 35;
  bool get isAnalog => inputIndex == analogInputIndex;
  AnalogCondition? analog;
  bool get isStartup => inputIndex == startupInputIndex;
  int inputIndex;
  bool expectedState;
  ConditionTrigger trigger;
	bool negated;

  InputCondition({
    required this.inputIndex,
    this.rtc,
    this.analog,
    this.expectedState = true,
    ConditionTrigger? trigger,
		this.negated = false,
  }) : trigger = trigger ??
            (expectedState ? ConditionTrigger.highLevel : ConditionTrigger.lowLevel);

  Map<String, dynamic> toJson() => {
        'inputIndex': inputIndex,
        if (isRtc) 'rtc': rtc!.toJson(),
        if (isAnalog) 'analog': analog!.toJson(),
        'expectedState': expectedState,
        'trigger': trigger.name,
				'negated': false,
      };

  factory InputCondition.fromJson(Map<String, dynamic> json) {
    final expectedState = json['expectedState'] as bool? ?? true;
    final index = json['inputIndex'] as int;
    final rtc = json['rtc'];
    final analog = json['analog'];
    if (index == analogInputIndex ? (analog is! Map || json['trigger'] != 'highLevel' || !expectedState || json['negated'] == true) : analog != null) {
      throw const FormatException('Geçersiz analog koşulu.');
    }
    final trigger = json['trigger'] as String?;
    if (index == rtcInputIndex &&
        (rtc is! Map || json['negated'] == true ||
         (trigger != 'highLevel' && trigger != 'lowLevel'))) {
      throw const FormatException('Geçersiz RTC koşulu.');
    }
    if (index != rtcInputIndex && rtc != null) {
      throw const FormatException('Geçersiz RTC girişi.');
    }
    return InputCondition(
  inputIndex: index,
  analog: analog == null ? null : AnalogCondition.fromJson(Map<String, dynamic>.from(analog as Map)),
  rtc: rtc == null ? null : RtcCondition.fromJson(Map<String, dynamic>.from(rtc as Map)),
  expectedState: index == rtcInputIndex ? trigger == 'highLevel' : expectedState,
  trigger: json['trigger'] == null
      ? null
      : ConditionTrigger.values.byName(json['trigger'] as String),
  negated: false,
);
  }
}

/// An ordered operation within the ISE section.
class ControlAction {
  ControlActionType type;
  int outputIndex;
  bool outputState;
  int durationMs;
  int offDurationMs;
  int onDelayMs;
  int offDelayMs;
  int onrDelayMs;
  int blinkStartDelayMs = 0;
  int blinkCount = 0;
  int blinkOnMinMs = 0;
  int blinkOnMaxMs = 0;
  int blinkOffMinMs = 0;
  int blinkOffMaxMs = 0;
  int stairWarningBeforeMs = 0;
  int stairWarningOffMs = 0;
  bool stairRetrigger = true;
  int multiLongPressMs = 2000;

  // Siemens-style function parameters. Times are stored in milliseconds.
  // These fields are independent of the legacy ON/ONR/OFF parameters.
  int timerTMs = 0;
  int timerTHMs = 0;
  int timerTLMs = 0;
  bool timerTHRandom = false;
  bool timerTLRandom = false;
  int timerN = 1;
  int timerWarningBeforeMs = 0;
  int timerWarningOffMs = 0;
  String stopwatchTimeBase = 'seconds';
	int resetInputIndex = 2;
	bool timerRepeat = false;
	bool timerRetrigger = false;
  bool virtualStart = false;
	
	// Counter parameters
	int counterInputIndex = 1;
	int directionInputIndex = 2;
	int counterStartValue = 0;
	int counterOn = 10;
	int counterOff = 5;
	
	// Hours Counter
  int hoursEnableInputIndex = 1;
  int hoursResetAllInputIndex = 3;
  int hoursTargetMs = 3600000; // 1 saat
	
	// Threshold Trigger
	int thresholdInputIndex = 1;
	int thresholdGateMs = 1000;
	int thresholdOn = 10;
	int thresholdOff = 5;

  static const Set<ControlActionType> timerTypes = {
    ControlActionType.onOffDelay,
    ControlActionType.wipingRelay, ControlActionType.edgeWipingRelay,
    ControlActionType.asynchronousPulse, ControlActionType.randomGenerator,
    ControlActionType.stairwayTimer, ControlActionType.multipleFunctionTimer,
    ControlActionType.stopwatchTimer,
  };
static const Set<ControlActionType> counterTypes = {
  ControlActionType.upDownCounter,
  ControlActionType.hoursCounter,
	ControlActionType.thresholdTrigger,
};
  ControlAction.timer(ControlActionType timerType, {this.outputIndex = 1})
      : assert(timerTypes.contains(timerType)),
        type = timerType,
        outputState = true,
        durationMs = 0,
        offDurationMs = 0,
        onDelayMs = 0,
        offDelayMs = 0,
        onrDelayMs = 0;

	ControlAction.counter(ControlActionType counterType, {this.outputIndex = 1})
    : assert(counterTypes.contains(counterType)),
      type = counterType,
      outputState = true,
      durationMs = 0,
      offDurationMs = 0,
      onDelayMs = 0,
      offDelayMs = 0,
      onrDelayMs = 0;
			
  ControlAction.output({this.outputIndex = 1, this.outputState = true, this.onDelayMs = 0, this.offDelayMs = 0, this.onrDelayMs = 0})
      : type = ControlActionType.setOutput,
        durationMs = 1000,
        offDurationMs = 0;

  ControlAction.set({this.outputIndex = 1, this.onDelayMs = 0, this.offDelayMs = 0, this.onrDelayMs = 0})
      : type = ControlActionType.setLatch,
        outputState = true,
        durationMs = 0,
        offDurationMs = 0;

  ControlAction.reset({this.outputIndex = 1, this.onDelayMs = 0, this.offDelayMs = 0, this.onrDelayMs = 0})
      : type = ControlActionType.resetLatch,
        outputState = false,
        durationMs = 0,
        offDurationMs = 0;

  ControlAction.toggle({this.outputIndex = 1, this.onDelayMs = 0, this.offDelayMs = 0, this.onrDelayMs = 0})
      : type = ControlActionType.toggleOutput,
        outputState = false,
        durationMs = 0,
        offDurationMs = 0;

  ControlAction.blink({this.outputIndex = 1, this.durationMs = 3000, this.offDurationMs = 3000, this.onDelayMs = 0, this.offDelayMs = 0, this.onrDelayMs = 0})
      : type = ControlActionType.blinkOutput,
        outputState = true;

  ControlAction.stairway({this.outputIndex = 1, this.durationMs = 60000})
      : type = ControlActionType.stairwayOutput,
        outputState = true,
        offDurationMs = 0,
        onDelayMs = 0,
        offDelayMs = 0,
        onrDelayMs = 0;

  ControlAction.multiSwitch({this.outputIndex = 1, this.durationMs = 60000})
      : type = ControlActionType.multiSwitchOutput,
        outputState = true,
        offDurationMs = 0,
        onDelayMs = 0,
        offDelayMs = 0,
        onrDelayMs = 0;

  ControlAction.stopwatch({this.outputIndex = 1, this.durationMs = 30000})
      : type = ControlActionType.stopwatchOutput,
        outputState = true,
        offDurationMs = 0,
        onDelayMs = 0,
        offDelayMs = 0,
        onrDelayMs = 0;

  ControlAction.delay({this.durationMs = 1000, this.onDelayMs = 0, this.offDelayMs = 0, this.onrDelayMs = 0})
      : type = ControlActionType.delay,
        outputIndex = 1,
        outputState = true,
        offDurationMs = 0;

  Map<String, dynamic> toJson() => {
  'type': type.name,

  if (counterTypes.contains(type)) ...{
    'counterInputIndex': counterInputIndex,
    'directionInputIndex': directionInputIndex,
    'resetInputIndex': resetInputIndex,
    'counterStartValue': counterStartValue,
    'counterOn': counterOn,
    'counterOff': counterOff,
  },

  if (type == ControlActionType.hoursCounter) ...{
    'hoursEnableInputIndex': hoursEnableInputIndex,
    'hoursResetAllInputIndex': hoursResetAllInputIndex,
    'hoursTargetMs': hoursTargetMs,
  },

  if (type == ControlActionType.thresholdTrigger) ...{
    'thresholdInputIndex': thresholdInputIndex,
    'thresholdGateMs': thresholdGateMs,
    'thresholdOn': thresholdOn,
    'thresholdOff': thresholdOff,
  },

  if (timerTypes.contains(type)) ...{
    'timerTMs': timerTMs,

    if (const {
      ControlActionType.onOffDelay,
      ControlActionType.wipingRelay,
      ControlActionType.edgeWipingRelay,
      ControlActionType.asynchronousPulse,
      ControlActionType.randomGenerator,
      ControlActionType.stopwatchTimer,
    }.contains(type))
      'virtualStart': virtualStart,

    'timerTHMs': timerTHMs,
    'timerTLMs': timerTLMs,
    'timerTHRandom': timerTHRandom,
    'timerTLRandom': timerTLRandom,
    'timerN': timerN,
    'timerWarningBeforeMs': timerWarningBeforeMs,
    'timerWarningOffMs': timerWarningOffMs,
    'stopwatchTimeBase': stopwatchTimeBase,

    if (type == ControlActionType.onOffDelay ||
        type == ControlActionType.edgeWipingRelay ||
        type == ControlActionType.stairwayTimer)
      'timerRepeat': timerRepeat,

    if (type == ControlActionType.onOffDelay ||
        type == ControlActionType.edgeWipingRelay ||
        type == ControlActionType.stairwayTimer)
      'timerRetrigger': timerRetrigger,

    if (type == ControlActionType.onOffDelay ||
        type == ControlActionType.stopwatchTimer ||
        ((type == ControlActionType.edgeWipingRelay ||
          type == ControlActionType.stairwayTimer) && timerRepeat))
      'resetInputIndex': resetInputIndex,
  },

  if (type != ControlActionType.delay) ...{
    'outputIndex': outputIndex,
    'outputState': outputState,
  },

  if (type == ControlActionType.delay ||
      type == ControlActionType.blinkOutput ||
      type == ControlActionType.stairwayOutput ||
      type == ControlActionType.multiSwitchOutput ||
      type == ControlActionType.stopwatchOutput)
    'durationMs': durationMs,

  if (type == ControlActionType.blinkOutput)
    'offDurationMs': offDurationMs,

  if (type == ControlActionType.blinkOutput)
    'blinkStartDelayMs': blinkStartDelayMs,

  if (type == ControlActionType.blinkOutput)
    'blinkCount': blinkCount,

  if (type == ControlActionType.blinkOutput)
    'blinkOnMinMs': blinkOnMinMs,

  if (type == ControlActionType.blinkOutput)
    'blinkOnMaxMs': blinkOnMaxMs,

  if (type == ControlActionType.blinkOutput)
    'blinkOffMinMs': blinkOffMinMs,

  if (type == ControlActionType.blinkOutput)
    'blinkOffMaxMs': blinkOffMaxMs,

  if (type == ControlActionType.stairwayOutput ||
      type == ControlActionType.multiSwitchOutput)
    'stairWarningBeforeMs': stairWarningBeforeMs,

  if (type == ControlActionType.stairwayOutput ||
      type == ControlActionType.multiSwitchOutput)
    'stairWarningOffMs': stairWarningOffMs,

  if (type == ControlActionType.stairwayOutput)
    'stairRetrigger': stairRetrigger,

  if (type == ControlActionType.multiSwitchOutput)
    'multiLongPressMs': multiLongPressMs,

  if (type != ControlActionType.delay) ...{
    'onDelayMs': onrDelayMs > 0 ? 0 : onDelayMs,
    'offDelayMs': offDelayMs,
    'onrDelayMs': onrDelayMs,
  },
};
  factory ControlAction.fromJson(Map<String, dynamic> json) {
    final type = ControlActionType.values.byName(json['type'] as String);
    // Old standalone TON/TOF programs are loaded as the unified timer.
    if (type == ControlActionType.onDelay || type == ControlActionType.offDelay) {
      final oldT = json['timerTMs'] as int? ?? 0;
      return ControlAction.timer(ControlActionType.onOffDelay,
          outputIndex: json['outputIndex'] as int? ?? 1)
        ..timerTHMs = type == ControlActionType.onDelay ? oldT : 0
        ..timerTLMs = type == ControlActionType.offDelay ? oldT : 0;
    }
		if (ControlAction.counterTypes.contains(type)) {
  return ControlAction.counter(
    type,
    outputIndex: json['outputIndex'] as int? ?? 1,
  )
    ..counterInputIndex = json['counterInputIndex'] as int? ?? 1
    ..directionInputIndex = json['directionInputIndex'] as int? ?? 2
    ..resetInputIndex = json['resetInputIndex'] as int? ?? 3
    ..counterStartValue = json['counterStartValue'] as int? ?? 0
    ..counterOn = json['counterOn'] as int? ?? 10
    ..counterOff = json['counterOff'] as int? ?? 5
..hoursEnableInputIndex =
    json['hoursEnableInputIndex'] as int? ?? 1
..hoursResetAllInputIndex =
    json['hoursResetAllInputIndex'] as int? ?? 3
..hoursTargetMs =
    json['hoursTargetMs'] as int? ?? 3600000
		
		..thresholdInputIndex =
    json['thresholdInputIndex'] as int? ?? 1
..thresholdGateMs =
    json['thresholdGateMs'] as int? ?? 1000
..thresholdOn =
    json['thresholdOn'] as int? ?? 10
..thresholdOff =
    json['thresholdOff'] as int? ?? 5;
}
    if (ControlAction.timerTypes.contains(type)) {
      return ControlAction.timer(type, outputIndex: json['outputIndex'] as int? ?? 1)
        ..timerTMs = json['timerTMs'] as int? ?? 0
        ..virtualStart = json['virtualStart'] as bool? ?? false
        ..timerTHMs = json['timerTHMs'] as int? ?? 0
        ..timerTLMs = json['timerTLMs'] as int? ?? 0
        ..timerTHRandom = json['timerTHRandom'] as bool? ?? false
        ..timerTLRandom = json['timerTLRandom'] as bool? ?? false
        ..timerN = json['timerN'] as int? ?? 1
        ..timerWarningBeforeMs = json['timerWarningBeforeMs'] as int? ?? 0
        ..timerWarningOffMs = json['timerWarningOffMs'] as int? ?? 0
        ..stopwatchTimeBase = json['stopwatchTimeBase'] as String? ?? 'seconds'
				..timerRepeat = json['timerRepeat'] as bool? ?? false
				..timerRetrigger = json['timerRetrigger'] as bool? ?? false
..resetInputIndex = json['resetInputIndex'] as int? ?? 2;
    }

    if (type == ControlActionType.setLatch) {
      return ControlAction.set(outputIndex: json['outputIndex'] as int? ?? 1, onDelayMs: json['onDelayMs'] as int? ?? 0, offDelayMs: json['offDelayMs'] as int? ?? 0, onrDelayMs: json['onrDelayMs'] as int? ?? 0);
    }
    if (type == ControlActionType.resetLatch) {
      return ControlAction.reset(outputIndex: json['outputIndex'] as int? ?? 1, onDelayMs: json['onDelayMs'] as int? ?? 0, offDelayMs: json['offDelayMs'] as int? ?? 0, onrDelayMs: json['onrDelayMs'] as int? ?? 0);
    }
    if (type == ControlActionType.blinkOutput) {
      return ControlAction.blink(outputIndex: json['outputIndex'] as int? ?? 1, durationMs: json['durationMs'] as int? ?? 3000, offDurationMs: json['offDurationMs'] as int? ?? 3000, onDelayMs: json['onDelayMs'] as int? ?? 0, offDelayMs: json['offDelayMs'] as int? ?? 0, onrDelayMs: json['onrDelayMs'] as int? ?? 0)
        ..blinkStartDelayMs = json['blinkStartDelayMs'] as int? ?? 0
        ..blinkCount = json['blinkCount'] as int? ?? 0
        ..blinkOnMinMs = json['blinkOnMinMs'] as int? ?? 0
        ..blinkOnMaxMs = json['blinkOnMaxMs'] as int? ?? 0
        ..blinkOffMinMs = json['blinkOffMinMs'] as int? ?? 0
        ..blinkOffMaxMs = json['blinkOffMaxMs'] as int? ?? 0;
    }
    if (type == ControlActionType.stairwayOutput) {
      return ControlAction.stairway(outputIndex: json['outputIndex'] as int? ?? 1, durationMs: json['durationMs'] as int? ?? 60000)
        ..stairWarningBeforeMs = json['stairWarningBeforeMs'] as int? ?? 0
        ..stairWarningOffMs = json['stairWarningOffMs'] as int? ?? 0
        ..stairRetrigger = json['stairRetrigger'] as bool? ?? true;
    }
    if (type == ControlActionType.multiSwitchOutput) {
      return ControlAction.multiSwitch(outputIndex: json['outputIndex'] as int? ?? 1, durationMs: json['durationMs'] as int? ?? 60000)
        ..multiLongPressMs = json['multiLongPressMs'] as int? ?? 2000
        ..stairWarningBeforeMs = json['stairWarningBeforeMs'] as int? ?? 0
        ..stairWarningOffMs = json['stairWarningOffMs'] as int? ?? 0;
    }
    if (type == ControlActionType.stopwatchOutput) {
      return ControlAction.stopwatch(outputIndex: json['outputIndex'] as int? ?? 1,
          durationMs: json['durationMs'] as int? ?? 30000);
    }
    if (type == ControlActionType.toggleOutput) {
      return ControlAction.toggle(outputIndex: json['outputIndex'] as int? ?? 1, onDelayMs: json['onDelayMs'] as int? ?? 0, offDelayMs: json['offDelayMs'] as int? ?? 0, onrDelayMs: json['onrDelayMs'] as int? ?? 0);
    }
    return type == ControlActionType.delay
        ? ControlAction.delay(durationMs: json['durationMs'] as int? ?? 1000)
        : ControlAction.output(
            outputIndex: json['outputIndex'] as int? ?? 1,
            outputState: json['outputState'] as bool? ?? true,
            onDelayMs: json['onDelayMs'] as int? ?? 0,
            offDelayMs: json['offDelayMs'] as int? ?? 0,
            onrDelayMs: json['onrDelayMs'] as int? ?? 0,
          );
  }
}

/// A parenthesized group of input conditions (e.g. I1 AND I2).
/// The editor will use these groups for mixed logical expressions.
class ConditionSubgroup {
  LogicOperator logicOperator;
	bool negated;
  final List<InputCondition> conditions;
	final List<LogicOperator> conditionOperators;
  ConditionSubgroup({
		this.logicOperator = LogicOperator.and,
		this.negated = false,
		List<InputCondition>? conditions,
		List<LogicOperator>? conditionOperators,
	})  : conditions = conditions ?? [],
      conditionOperators = conditionOperators ?? [];
  Map<String, dynamic> toJson() => {
  'logicOperator': logicOperator.name,
  'negated': false,
  'conditions': conditions.map((e) => e.toJson()).toList(),
  'conditionOperators':
      conditionOperators.map((e) => e.name).toList(),
};

  factory ConditionSubgroup.fromJson(Map<String, dynamic> json) =>
    ConditionSubgroup(
      logicOperator: LogicOperator.values.byName(
          json['logicOperator'] as String? ?? 'and'),
      negated: false,
      conditions: (json['conditions'] as List? ?? [])
          .map((e) => InputCondition.fromJson(
              Map<String, dynamic>.from(e as Map)))
          .toList(),
      conditionOperators: (json['conditionOperators'] as List? ?? [])
          .map((e) => LogicOperator.values.byName(e as String))
          .toList(),
    );
}

/// One EGER-ISE rule. Runtime state is deliberately NOT stored here.
class ControlConditionGroup {
  final String id;
  LogicOperator logicOperator;
	final List<LogicOperator> conditionOperators;
  final List<InputCondition> conditions;
  // Optional grouped expression. Empty means use the existing conditions.
  final List<ConditionSubgroup> conditionGroups;
  int get effectiveConditionCount => conditionGroups.isEmpty
      ? conditions.length
      : conditionGroups.fold<int>(0, (sum, group) => sum + group.conditions.length);
  Iterable<InputCondition> get effectiveConditions => conditionGroups.isEmpty
      ? conditions : conditionGroups.expand((g) => g.conditions);
  bool get hasRtc => effectiveConditions.any((c) => c.isRtc);
  bool get hasAnalog => effectiveConditions.any((c) => c.isAnalog);
  bool get hasSpecialCondition => hasRtc || hasAnalog;
  LogicOperator groupsOperator;
  final List<ControlAction> actions;
	final List<LogicOperator> groupOperators;
  OutputBehavior outputBehavior;
  /// TON: condition must remain true for this duration before rule matches.
  int onDelayMs;
  /// TOF: keep the effective condition true this long after raw condition falls.
  int offDelayMs;

  RuleRunPolicy runPolicy;
  RuleExecutionMode executionMode;
  RetriggerBehavior retriggerBehavior;
  ConditionLostBehavior conditionLostBehavior;

  ControlConditionGroup({
    required this.id,
    this.logicOperator = LogicOperator.and,
    List<InputCondition>? conditions,
    List<ConditionSubgroup>? conditionGroups,
		this.groupsOperator = LogicOperator.or,
		List<LogicOperator>? groupOperators,
		List<ControlAction>? actions,
		List<LogicOperator>? conditionOperators,
    this.outputBehavior = OutputBehavior.followCondition,
    this.onDelayMs = 0,
    this.offDelayMs = 0,
    this.runPolicy = RuleRunPolicy.repeat,
    this.executionMode = RuleExecutionMode.continuous,
    this.retriggerBehavior = RetriggerBehavior.ignore,
    this.conditionLostBehavior = ConditionLostBehavior.continueRunning,
  })  : conditions = conditions ?? [],
  conditionGroups = conditionGroups ?? [],
  conditionOperators = conditionOperators ?? [],
  groupOperators = groupOperators ?? [],
  actions = actions ?? [];

  Map<String, dynamic> toJson() => {
        'id': id,
        'logicOperator': logicOperator.name,
        if (conditionGroups.isEmpty) ...{
					'conditions': conditions.map((e) => e.toJson()).toList(),
					'conditionOperators': conditionOperators.map((e) => e.name).toList(),
				},
        if (conditionGroups.isNotEmpty) ...{
					'groupsOperator': groupsOperator.name,
					'groupOperators': groupOperators.map((e) => e.name).toList(),
					'conditionGroups': conditionGroups.map((e) => e.toJson()).toList(),
				},
        'actions': actions.map((e) => e.toJson()).toList(),
        'outputBehavior': outputBehavior.name,
        'onDelayMs': onDelayMs,
        'offDelayMs': offDelayMs,
        'runPolicy': runPolicy.name,
        'executionMode': executionMode.name,
        'retriggerBehavior': retriggerBehavior.name,
        'conditionLostBehavior': conditionLostBehavior.name,
      };

  factory ControlConditionGroup.fromJson(Map<String, dynamic> json) =>
      ControlConditionGroup(
        id: json['id'] as String,
        groupOperators: (json['groupOperators'] as List? ?? [])
				.map((e) => LogicOperator.values.byName(e as String))
				.toList(),
        conditions: (json['conditions'] as List? ?? [])
            .map((e) => InputCondition.fromJson(Map<String, dynamic>.from(e as Map)))
            .toList(),
        groupsOperator: LogicOperator.values.byName(
            json['groupsOperator'] as String? ?? 'or'),
        conditionGroups: (json['conditionGroups'] as List? ?? [])
            .map((e) => ConditionSubgroup.fromJson(Map<String, dynamic>.from(e as Map)))
            .toList(),
				conditionOperators: (json['conditionOperators'] as List? ?? [])
						.map((e) => LogicOperator.values.byName(e as String))
						.toList(),
        actions: (json['actions'] as List? ?? [])
            .map((e) => ControlAction.fromJson(Map<String, dynamic>.from(e as Map)))
            .toList(),
        outputBehavior: OutputBehavior.values.byName(
            json['outputBehavior'] as String? ?? 'followCondition'),
        onDelayMs: json['onDelayMs'] as int? ?? 0,
        offDelayMs: json['offDelayMs'] as int? ?? 0,
        runPolicy: RuleRunPolicy.values.byName(
            json['runPolicy'] as String? ?? 'repeat'),
        executionMode: RuleExecutionMode.values.byName(
            json['executionMode'] as String? ?? 'continuous'),
        retriggerBehavior: RetriggerBehavior.values.byName(
            json['retriggerBehavior'] as String? ?? 'ignore'),
        conditionLostBehavior: ConditionLostBehavior.values.byName(
            json['conditionLostBehavior'] as String? ?? 'continueRunning'),
      );
}

class ControlBlock {
  final String id;
  final List<ControlConditionGroup> groups;

  // Temporary compatibility with the current Flutter editor / diagram.
  // Remove these fields when that UI is migrated to groups only.
  LogicOperator logicOperator;
  OutputBehavior outputBehavior;
  final List<InputCondition> conditions;
  int outputIndex;
  bool outputState;

  ControlBlock({
    required this.id,
    List<ControlConditionGroup>? groups,
    this.logicOperator = LogicOperator.and,
    this.outputBehavior = OutputBehavior.followCondition,
    List<InputCondition>? conditions,
    this.outputIndex = 1,
    this.outputState = true,
  })  : groups = groups ?? [],
        conditions = conditions ?? [];

  Map<String, dynamic> toJson() => {
        'id': id,
        'groups': groups.map((e) => e.toJson()).toList(),
      };

  factory ControlBlock.fromJson(Map<String, dynamic> json) => ControlBlock(
        id: json['id'] as String,
        groups: (json['groups'] as List? ?? [])
            .map((e) => ControlConditionGroup.fromJson(
                Map<String, dynamic>.from(e as Map)))
            .toList(),
      );
}
