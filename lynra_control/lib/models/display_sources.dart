import 'control_block.dart';
import 'control_program.dart';
import 'display_settings.dart';

/// IDs are the engine's LynraFieldId and LynraActionType, not Dart enum indices.
enum DisplayValueKind { count, time, boolean }

class DisplayValueSource {
  final int id;
  final String tr, en;
  final DisplayValueKind kind;
  final int defaultFormat;
  final String defaultTitle;
  const DisplayValueSource(this.id, this.tr, this.en, this.kind,
      this.defaultFormat, this.defaultTitle);

  List<int> get formats => switch (kind) {
    DisplayValueKind.count => const [0],
    DisplayValueKind.time => const [0, 1, 2, 3],
    DisplayValueKind.boolean => const [4, 0],
  };
  String unitFor(int format) {
    if (kind == DisplayValueKind.time) {
      return switch (format) { 0 => 'MS', 1 => 'SN', 2 => 'DK', 3 => 'SAAT', _ => '' };
    }
    return id == 7 || id == 14 || id == 34 ? 'ADET' : '';
  }
}

class DisplayActionSource {
  final int rule, action, type, output;
  final String tr, en;
  final List<DisplayValueSource> values;
  const DisplayActionSource(this.rule, this.action, this.type, this.output,
      this.tr, this.en, this.values);
  String label(bool turkish) => 'R$rule/A$action • ${turkish ? tr : en}'
      '${output == 0 ? "" : " (Q$output)"}';

  DisplayValueSource? valueFor(int id) {
    for (final v in values) {
      if (v.id == id) return v;
    }
    return null;
  }
}

class DisplaySources {
  static const elapsed = DisplayValueSource(9, 'Geçen süre', 'Elapsed time',
      DisplayValueKind.time, 1, 'SÜRE');
  static const remaining = DisplayValueSource(36, 'Kalan süre', 'Remaining time',
      DisplayValueKind.time, 1, 'KALAN SÜRE');
  static const execution = DisplayValueSource(31, 'Fonksiyon durumu (0/1/2)',
      'Execution state (0/1/2)', DisplayValueKind.count, 0, 'DURUM');
  static const output = DisplayValueSource(35, 'Çıkış durumu', 'Output state',
      DisplayValueKind.boolean, 4, 'ÇIKIŞ');
  static const counter = DisplayValueSource(7, 'Sayaç değeri', 'Counter value',
      DisplayValueKind.count, 0, 'SAYAÇ');
  static const hoursElapsed = DisplayValueSource(32, 'Çalışma süresi', 'Elapsed operating time',
      DisplayValueKind.time, 3, 'ÇALIŞMA');
  static const hoursTotal = DisplayValueSource(33, 'Toplam çalışma süresi', 'Total operating time',
      DisplayValueKind.time, 3, 'TOPLAM');
  static const lastCount = DisplayValueSource(34, 'Son ölçüm darbe sayısı', 'Last pulse count',
      DisplayValueKind.count, 0, 'SON ÖLÇÜM');
  static const pulse = DisplayValueSource(14, 'Anlık darbe sayısı', 'Current pulse count',
      DisplayValueKind.count, 0, 'DARBE');
  static const randomPending = DisplayValueSource(37, 'Rastgele bekleme', 'Random wait',
      DisplayValueKind.boolean, 4, 'BEKLEME');
  static const permanent = DisplayValueSource(38, 'Sürekli ON', 'Permanent ON',
      DisplayValueKind.boolean, 4, 'SÜREKLİ ON');

  // Same flattened block/group ordering as plcConvertProgram.
  // Match lynra_plc_get_values (not the static configuration parameters).
  static List<DisplayActionSource> fromProgram(ControlProgram program) {
    final sources = <DisplayActionSource>[];
    var rule = 0;
    for (final block in program.controlBlocks) {
      for (final group in block.groups) {
        rule++;
        final hasWait = group.actions.any((a) => a.type == ControlActionType.delay);
        for (var i = 0; i < group.actions.length; i++) {
          final a = group.actions[i];
          final info = switch (a.type) {
            ControlActionType.onOffDelay => (2, 'Açma/Kapanma gecikmesi', 'On/off delay', const [elapsed, execution, output]),
            ControlActionType.wipingRelay => (4, 'Darbe rölesi', 'Wiping relay', const [elapsed, execution, output]),
            ControlActionType.edgeWipingRelay => (5, 'Kenar tetiklemeli darbe', 'Edge wiping relay', const [elapsed, execution, output]),
            ControlActionType.asynchronousPulse => (6, 'Asenkron darbe üreteci', 'Asynchronous pulse', const [elapsed, execution, output]),
            ControlActionType.randomGenerator => (7, 'Rastgele üreteç', 'Random generator', const [remaining, randomPending, execution, output]),
            ControlActionType.stairwayTimer => (8, 'Merdiven otomatiği', 'Stairway timer', const [elapsed, execution, output]),
            ControlActionType.multipleFunctionTimer => (9, 'Çok işlevli anahtar', 'Multifunction timer', const [elapsed, permanent, execution, output]),
            ControlActionType.stopwatchTimer => (10, 'Kronometre', 'Stopwatch', const [elapsed, execution, output]),
            ControlActionType.upDownCounter => (11, 'İleri/geri sayıcı', 'Up/down counter', const [counter, execution, output]),
            ControlActionType.hoursCounter => (12, 'Çalışma saati sayacı', 'Hours counter', const [hoursTotal, hoursElapsed, execution, output]),
            ControlActionType.thresholdTrigger => (13, 'Frekans eşik tetikleyici', 'Threshold trigger', const [lastCount, pulse, execution, output]),
            ControlActionType.delay => (14, 'Bekle', 'Wait', const [elapsed, remaining, execution]),
            ControlActionType.setOutput => (a.outputState ? 18 : 19,
              a.outputState ? 'Çıkış ON' : 'Çıkış OFF', a.outputState ? 'Output ON' : 'Output OFF', const <DisplayValueSource>[]),
            ControlActionType.setLatch => (20, 'SET', 'SET', const <DisplayValueSource>[]),
            ControlActionType.resetLatch => (21, 'RESET', 'RESET', const <DisplayValueSource>[]),
            ControlActionType.toggleOutput => (22, 'TOGGLE', 'TOGGLE', const <DisplayValueSource>[]),
            _ => null,
          };
          if (info == null || rule > 32 || i >= 8) continue;
          final values = hasWait
              ? (info.$1 == 14 ? const [elapsed, remaining, execution] : const [execution, output])
              : info.$4;
          // Plain output operations outside a WAIT sequence have no diagnostics.
          if (values.isEmpty) continue;
          sources.add(DisplayActionSource(rule, i+1, info.$1,
              info.$1 == 14 ? 0 : a.outputIndex, info.$2, info.$3, values));
        }
      }
    }
    return sources;
  }

  static DisplayActionSource? match(List<DisplayActionSource> sources, DisplayField field) {
    for (final s in sources) {
      if (s.rule == field.rule && s.action == field.action && s.type == field.actionType &&
          s.valueFor(field.fieldId) != null) return s;
    }
    return null;
  }

  static bool valid(List<DisplayActionSource> sources, DisplayField field) {
    final source = match(sources, field);
    return source != null && source.valueFor(field.fieldId)!.formats.contains(field.format);
  }
}
