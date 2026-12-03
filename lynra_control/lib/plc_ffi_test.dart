import 'services/lynra_plc_ffi.dart' as bridge;
import 'dart:ffi';
import 'package:ffi/ffi.dart' as ffi;

import 'models/control_block.dart';
import 'services/lynra_plc_converter.dart';

void main() {
final plc = bridge.LynraPlcFfi();
plc.printStructSizes();
  final engine = plc.createEngine();

  if (engine == nullptr) {
    throw StateError('PLC engine creation failed');
  }

  print('PLC engine created: $engine');
	
	
final success = plc.scan(engine, 100, 0);

print('PLC scan result: $success');

final outputs = plc.getOutputs(engine);
print('PLC outputs: $outputs');


final flutterRule = ControlConditionGroup(
  id: 'test-rule-1',
  conditions: [
    InputCondition(
      inputIndex: 1,
      trigger: ConditionTrigger.highLevel,
    ),
  ],
  actions: [
    ControlAction.output(
      outputIndex: 1,
      outputState: true,
    ),
  ],
);


final flutterRule2 = ControlConditionGroup(
  id: 'test-rule-2',
  conditions: [
    InputCondition(
      inputIndex: 2,
      trigger: ConditionTrigger.highLevel,
    ),
  ],
  actions: [
    ControlAction.output(
      outputIndex: 2,
      outputState: true,
    ),
  ],
);


final convertedRule = ffi.calloc<bridge.LynraRule>(2);


  LynraPlcConverter.writeRule(
    flutterRule,
    convertedRule.ref,
    1,
  );
LynraPlcConverter.writeRule(
  flutterRule2,
  (convertedRule + 1).ref,
  2,
);
  print('Converted rule ID: ${convertedRule.ref.id}');
  print('Converted conditions: ${convertedRule.ref.conditionCount}');
  print('Converted actions: ${convertedRule.ref.actionCount}');
  print('Converted input: ${convertedRule.ref.conditions[0].inputIndex}');
  print('Converted output: ${convertedRule.ref.actions[0].outputIndex}');
 


try {
  final loaded = plc.loadRules(
    engine,
    convertedRule,
    2,
  );

  print('PLC rules loaded: $loaded');

  if (!loaded) {
    throw StateError('PLC rule loading failed');
  }

  plc.scan(engine, 200, 1);
  print('I1 ON -> outputs: ${plc.getOutputs(engine)}');

  plc.scan(engine, 300, 0);
  print('I1 OFF -> outputs: ${plc.getOutputs(engine)}');
	
	plc.scan(engine, 400, 2);
print('I2 ON -> outputs: ${plc.getOutputs(engine)}');

plc.scan(engine, 500, 0);
print('I2 OFF -> outputs: ${plc.getOutputs(engine)}');

plc.scan(engine, 600, 3);
print('I1 + I2 ON -> outputs: ${plc.getOutputs(engine)}');
} finally {
  ffi.calloc.free(convertedRule);
}



  plc.destroyEngine(engine);

  print('PLC engine destroyed successfully');
}
