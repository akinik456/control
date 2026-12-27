import '../lib/models/control_block.dart';
import '../lib/models/control_program.dart';
import '../lib/models/display_settings.dart';
import '../lib/models/display_sources.dart';

void check(bool condition, String message) {
  if (!condition) throw StateError(message);
}

void main() {
  final p = ControlProgram(name: 'Demo', controlBlocks: [
    ControlBlock(id: 'B1', groups: [
      ControlConditionGroup(id: 'R1', actions: [
        ControlAction.counter(ControlActionType.upDownCounter),
      ]),
      ControlConditionGroup(id: 'R2', actions: [
        ControlAction.timer(ControlActionType.stopwatchTimer),
      ]),
    ]),
    ControlBlock(id: 'B2', groups: [
      ControlConditionGroup(id: 'R3', actions: [
        ControlAction.counter(ControlActionType.hoursCounter),
      ]),
      ControlConditionGroup(id: 'R4', actions: [
        ControlAction.output(),
        ControlAction.delay(),
        ControlAction.output(outputState: false),
      ]),
      ControlConditionGroup(id: 'R5', actions: [ControlAction.output()]),
    ]),
  ]);
  final sources = DisplaySources.fromProgram(p);
  check(sources.length == 6, 'source count / plain output excluded');
  check(sources[0].rule == 1 && sources[0].type == 11 && sources[0].values.first.id == 7, 'counter');
  check(sources[1].rule == 2 && sources[1].type == 10 && sources[1].values.first.id == 9, 'stopwatch');
  check(sources[2].rule == 3 && sources[2].type == 12 && sources[2].values.first.id == 33, 'hours');
  check(sources[4].rule == 4 && sources[4].action == 2 && sources[4].type == 14 &&
      sources[4].valueFor(36) != null, 'wait sequence');
  final record = List<int>.filled(344, 0);
  record.setRange(0, 12, [0x4c,0x44,0x43,0x46,1,2,0,1,3,0,5,0]);
  final base = DisplaySettings(record, 1);
  const count = DisplayField(rule: 1, action: 1, actionType: 11, fieldId: 7,
      format: 0, decimals: 0, fontSize: 3, color: 0xf800, title: 'ÜRETİM', unit: 'ADET');
  const hours = DisplayField(rule: 3, action: 1, actionType: 12, fieldId: 33,
      format: 3, decimals: 3, fontSize: 2, color: 0xffe0, title: 'ÇALIŞMA', unit: 'SAAT');
  check(DisplaySources.valid(sources, count) && DisplaySources.valid(sources, hours), 'binding');
  final changed = base.withFields([count, hours, count, hours]);
  check(changed.layout == 4 && changed.bytes.length == 344, 'layout 4');
  check(changed.field(0).color == 0xf800 && changed.field(0).title == 'ÜRETİM', 'UTF-8 + color');
  check(changed.field(1).fieldId == 33 && changed.field(1).decimals == 3, 'field 2');
  check(changed.mode == 2 && changed.standardSeconds == 3 && changed.customSeconds == 5, 'general preserved');
  final one = changed.withFields([hours]);
  check(one.layout == 1 && one.bytes.sublist(12 + 83).every((b) => b == 0), 'inactive zero');
  check(!DisplayField.validText('🙂', 24) && DisplayField.validText('ÇığÖŞÜ', 24), 'glyph validation');
  print('TFT CUSTOM source mapping and codec PASS');
}
