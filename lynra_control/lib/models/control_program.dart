import 'signal_ref.dart';

import 'control_block.dart';
import 'program_step.dart';

class ControlProgram {
  String name;

  final List<ProgramStep> steps;
  final List<ControlBlock> controlBlocks;

  ControlProgram({
    required this.name,
    List<ProgramStep>? steps,
    List<ControlBlock>? controlBlocks,
  })  : steps = steps ?? [],
        controlBlocks = controlBlocks ?? [];

  bool get hasRtc => controlBlocks.any((b) => b.groups.any((r) => r.hasRtc));

  Iterable<(int, bool, bool)> get _signals sync* {
    for (final block in controlBlocks) {
      for (final rule in block.groups) {
        for (final c in rule.effectiveConditions) {
          if (!c.isStartup && !c.isRtc) yield (c.inputIndex, false, false);
        }
        for (final a in rule.actions) {
          if (a.type != ControlActionType.delay) yield (a.outputIndex, true, false);
          if (a.type == ControlActionType.onOffDelay ||
              a.type == ControlActionType.upDownCounter ||
              a.type == ControlActionType.hoursCounter ||
              a.type == ControlActionType.stopwatchTimer ||
              (a.type == ControlActionType.edgeWipingRelay && a.timerRepeat)) {
            yield (a.resetInputIndex, false, true);
          }
          if (a.type == ControlActionType.upDownCounter) {
            yield (a.counterInputIndex, false, false);
            yield (a.directionInputIndex, false, true);
          }
          if (a.type == ControlActionType.hoursCounter) {
            yield (a.hoursEnableInputIndex, false, false);
            yield (a.hoursResetAllInputIndex, false, true);
          }
          if (a.type == ControlActionType.thresholdTrigger) {
            yield (a.thresholdInputIndex, false, false);
          }
        }
      }
    }
  }

  bool get hasIqM => _signals.any((s) =>
      SignalRef.isMarker(s.$1) || (!s.$2 && SignalRef.isQSource(s.$1)));

  List<int> get usedMarkers => (_signals
      .map((s) => s.$1).where(SignalRef.isMarker).toSet().toList()..sort());

  void validateSignals({int? version}) {
    final v = version ?? (hasIqM ? 4 : hasRtc ? 3 : 2);
    for (final s in _signals) {
      final id = s.$1;
      final valid = s.$2
          ? SignalRef.isTarget(id, physical: v == 4 ? 4 : 32)
          : SignalRef.isSource(id, optional: s.$3, physical: v == 4 ? 4 : 32);
      if (!valid || (v < 4 && (SignalRef.isMarker(id) || SignalRef.isQSource(id)))) {
        throw FormatException('Geçersiz I/Q/M adresi: $id (format $v)');
      }
    }
  }

  Map<String, dynamic> toJson() => {
        'formatVersion': hasIqM ? 4 : hasRtc ? 3 : 2,
        'name': name,
        'steps': steps.map((step) => step.toJson()).toList(),
        'controlBlocks':
            controlBlocks.map((block) => block.toJson()).toList(),
      };

  factory ControlProgram.fromJson(Map<String, dynamic> json) {
    final version = json['formatVersion'];

    if (version != 1 && version != 2 && version != 3 && version != 4) {
      throw FormatException(
        'Unsupported program format version: $version',
      );
    }

    final program = ControlProgram(
      name: json['name'] as String,

      steps: ((json['steps'] as List?) ?? [])
          .map(
            (item) => ProgramStep.fromJson(
              Map<String, dynamic>.from(item as Map),
            ),
          )
          .toList(),

      controlBlocks: version == 2 || version == 3 || version == 4
          ? ((json['controlBlocks'] as List?) ?? [])
              .map(
                (item) => ControlBlock.fromJson(
                  Map<String, dynamic>.from(item as Map),
                ),
              )
              .toList()
          : [],
    );
    if (version != 3 && version != 4 && program.hasRtc) {
      throw const FormatException('RTC requires formatVersion 3');
    }
    program.validateSignals(version: version as int);
    return program;
  }
}
