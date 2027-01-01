import 'dart:convert';
import '../lib/models/analog_condition.dart';
import '../lib/models/analog_input_settings.dart';
import '../lib/models/control_block.dart';
import '../lib/models/control_program.dart';

void check(bool ok, String label) { if (!ok) throw StateError(label); }
void reject(void Function() fn) {
  try { fn(); } on FormatException { return; }
  throw StateError('Invalid settings accepted');
}
ControlProgram roundTrip(ControlProgram p) => ControlProgram.fromJson(jsonDecode(jsonEncode(p.toJson())) as Map<String, dynamic>);

void main() {
  const current = AnalogInputSettings(engineeringMax: 200000000, unit: 'bar', decimals: 1);
  current.validate();
  check(current.type.index == 1, 'Native current enum');
  check(current.parseRaw('13,6') == 13600, 'mA -> microamp');
  check(current.rawText(13600) == '13,6', 'microamp -> mA');
  check(!current.acceptsRaw(current.parseRaw('0')), 'zero current fault');
  check(current.acceptsRaw(4000) && current.acceptsRaw(20000), 'inclusive endpoints');
  check(!current.acceptsRaw(3999) && !current.acceptsRaw(20001), 'outside span');
  reject(() { current.parseRaw('13,6001'); });
  check(current.formatValue(120000000) == '120,0', 'display decimal count');
  check(current.formatValue(119999999) == '120,0', 'round display only');
  check(current.formatValue(-49999) == '0,0', 'negative zero display');
  check(current.formatValue(-50000) == '-0,1', 'negative half rounding');
  const voltage = AnalogInputSettings(type: AnalogInputType.voltage, engineeringMin: -50000000,
    engineeringMax: 150000000, unit: '°C', decimals: 2);
  voltage.validate();
  check(voltage.type.index == 0 && voltage.parseRaw('5,123456') == 5123456, 'V -> microvolt');
  check(voltage.acceptsRaw(0) && voltage.acceptsRaw(10000000), 'voltage endpoints');
  check(!voltage.acceptsRaw(-1), 'negative raw voltage');
  check(voltage.formatValue(-12345678) == '-12,35', 'negative display');
  const AnalogInputSettings(engineeringMin: 200000000, engineeringMax: 0).validate();
  reject(() { const AnalogInputSettings(engineeringMax: 0).validate(); });
  reject(() { const AnalogInputSettings(decimals: 7).validate(); });
  reject(() { const AnalogInputSettings(channel: 9).validate(); });
  reject(() { const AnalogInputSettings(engineeringMax: analogLimit + 1).validate(); });
  final rule = ControlConditionGroup(id: 'r1', conditions: [
    InputCondition(inputIndex: InputCondition.analogInputIndex,
      analog: const AnalogCondition(low: 120000000, hysteresis: 5000000, unit: 'bar')),
    InputCondition(inputIndex: 1),
  ], actions: [ControlAction.output(outputIndex: 1)]);
  final p = ControlProgram(name: 'Test', controlBlocks: [ControlBlock(id: 'main', groups: [rule])]);
  check(roundTrip(p).analogInput(1) == null, 'Step2 legacy file');
  p.setAnalogInput(current);
  final copy = roundTrip(p);
  check(copy.analogUnit(1) == 'bar' && copy.analogInput(1)!.engineeringMax == 200000000, 'Settings roundtrip');
  p.setAnalogInput(voltage);
  check(p.analogUnit(1) == '°C', 'Channel unit updated');
  check(rule.conditions.first.analog!.unit == '°C' && rule.conditions.first.analog!.low == 120000000, 'Rule unit only');
  check(roundTrip(p).analogInput(1)!.type == AnalogInputType.voltage, 'Voltage roundtrip');
  reject(() { ControlProgram.fromJson(p.toJson()..['formatVersion'] = 4); });
  reject(() { ControlProgram.fromJson(p.toJson()..['analogInputs'] = [current.toJson(), current.toJson()]); });
  reject(() { ControlProgram.fromJson(p.toJson()..['analogInputs'] = [current.toJson()]); });
  p.removeAnalogInput(1);
  check(p.hasAnalog && p.requiresAnalogFormat && p.analogInput(1) == null, 'Remove scaling keeps analog rule');
  final digital = ControlProgram(name: 'Digital');
  check(digital.toJson()['formatVersion'] == 2, 'Legacy digital');
  digital.setAnalogInput(current);
  check(digital.requiresAnalogFormat && !digital.hasAnalog && digital.toJson()['formatVersion'] == 5, 'Config-only format');
  digital.removeAnalogInput(1);
  check(!digital.requiresAnalogFormat && digital.toJson()['formatVersion'] == 2, 'Removing config restores legacy format');
  print('ANALOG SETTINGS PASS');
}
