import 'dart:convert';
import '../lib/models/analog_condition.dart';
import '../lib/models/control_block.dart';
import '../lib/models/control_program.dart';
import '../lib/models/rtc_condition.dart';

void check(bool v, String label) { if (!v) throw StateError(label); }
void reject(void Function() fn) {
  try { fn(); } on FormatException { return; }
  throw StateError('Invalid analog accepted');
}
ControlProgram program(InputCondition c) => ControlProgram(name: 'Analog test',
  controlBlocks: [ControlBlock(id: 'main', groups: [
    ControlConditionGroup(id: 'r1', conditions: [c], actions: [ControlAction.output(outputIndex: 1)])
  ])]);

void main() {
  check(analogParse('-12,345678') == -12345678, 'negative micro');
  check(analogText(-12345678) == '-12,345678', 'display micro');
  check(analogParse('0.000001') == 1, 'precision');
  check(analogParse('1000000000') == analogLimit, 'limit');
  reject(() { analogParse('1000000000.000001'); });
  reject(() { analogParse('1.0000001'); });
  reject(() { const AnalogCondition(channel: 9).validate(); });
  reject(() { const AnalogCondition(op: AnalogOperator.between, low: 2, high: 1).validate(); });
  reject(() { const AnalogCondition(op: AnalogOperator.outside, low: 0, high: 10, hysteresis: 6).validate(); });
  reject(() { const AnalogCondition(low: analogLimit, hysteresis: 1).validate(); });
  final p = program(InputCondition(inputIndex: InputCondition.analogInputIndex,
    analog: const AnalogCondition(low: 120000000, hysteresis: 5000000, unit: 'bar')));
  final raw = p.toJson();
  check(raw['formatVersion'] == 5, 'analog version');
  final copy = ControlProgram.fromJson(jsonDecode(jsonEncode(raw)) as Map<String, dynamic>);
  check(copy.hasAnalog && copy.analogChannels.single == 1, 'analog channels');
  final condition = copy.controlBlocks.single.groups.single.conditions.single;
  check(condition.analog!.low == 120000000 && condition.analog!.hysteresis == 5000000, 'binding');
  check(condition.analog!.summary == 'A1 ≥ 120 bar (H: 5)', 'summary');
  reject(() { ControlProgram.fromJson(p.toJson()..['formatVersion'] = 4); });
  final digital = program(InputCondition(inputIndex: 1));
  check(digital.toJson()['formatVersion'] == 2, 'digital version');
  final marker = program(InputCondition(inputIndex: 97));
  check(marker.toJson()['formatVersion'] == 4, 'marker version');
  final rtc = program(InputCondition(inputIndex: 34, rtc: RtcCondition.weekly(127, 0, 100)));
  check(rtc.toJson()['formatVersion'] == 3, 'RTC version');
  p.controlBlocks.single.groups.single.conditions.add(InputCondition(inputIndex: 97));
  p.validateSignals();
  check(p.hasIqM, 'Analog plus M');
  p.controlBlocks.single.groups.single.actions.single.virtualStart = true;
  reject(() { p.validateSignals(); });
  print('ANALOG MODEL PASS');
}
