import 'dart:convert';
import '../lib/models/analog_condition.dart';
import '../lib/models/analog_input_settings.dart';
import '../lib/models/control_block.dart';
import '../lib/models/control_program.dart';

void reject(ControlProgram p, String expected) {
  try { p.validateForTransfer(); }
  on FormatException catch (e) {
    if (!e.message.contains(expected)) throw StateError('Unexpected warning: ${e.message}');
    return;
  }
  throw StateError('Invalid program accepted: $expected');
}
ControlConditionGroup digital({String id='r1'}) => ControlConditionGroup(
  id: id, conditions: [InputCondition(inputIndex: 1)],
  actions: [ControlAction.output(outputIndex: 1)]);
ControlProgram program(List<ControlConditionGroup> rules) =>
  ControlProgram(name: 'Test', controlBlocks: [ControlBlock(id: 'b1',groups: rules)]);

void main() {
  final analog = ControlConditionGroup(id: 'a1', conditions: [
    InputCondition(inputIndex: InputCondition.analogInputIndex,
      analog: const AnalogCondition(low:120000000,hysteresis:5000000,unit:'bar')),
  ], actions:[ControlAction.output(outputIndex:1)]);
  final p=program([analog]);
  // Draft save/open stays possible before scale is supplied.
  final draft=ControlProgram.fromJson(jsonDecode(jsonEncode(p.toJson())) as Map<String,dynamic>);
  reject(draft,'A1 ölçeklendirme');
  p.setAnalogInput(const AnalogInputSettings(engineeringMax:200000000,unit:'bar'));
  p.validateForTransfer();
  p.removeAnalogInput(1);
  reject(p,'A1 ölçeklendirme');
  final dp=program([digital()]);
  dp.validateForTransfer();
  dp.setAnalogInput(const AnalogInputSettings());
  dp.validateForTransfer();
  dp.setAnalogInput(const AnalogInputSettings(channel:2));
  reject(dp,'yalnızca A1');
  reject(program([]),'en az bir kural');
  reject(program([ControlConditionGroup(id:'empty')]),'EĞER koşulu');
  final noAction=digital()..actions.clear();
  reject(program([noAction]),'İSE işlemi');
  reject(program([digital(),digital()]),'kimliği');
  final negative=digital()..onDelayMs=-1;
  reject(program([negative]),'negatif');
  final bad=digital();
  bad.conditions.first.inputIndex=96;
  reject(program([bad]),'I/Q/M');
  print('PROGRAM TRANSFER VALIDATION PASS');
}
