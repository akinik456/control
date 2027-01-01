import 'signal_ref.dart';
import 'analog_condition.dart';
import 'analog_input_settings.dart';

import 'control_block.dart';
import 'program_step.dart';

class ControlProgram {
  String name;

  final List<ProgramStep> steps;
  final List<ControlBlock> controlBlocks;
  final Map<int, AnalogInputSettings> _analogInputs;

  ControlProgram({
    required this.name,
    List<ProgramStep>? steps,
    List<ControlBlock>? controlBlocks,
    Map<int, AnalogInputSettings>? analogInputs,
  })  : steps = steps ?? [],
        controlBlocks = controlBlocks ?? [],
        _analogInputs = Map.of(analogInputs ?? const <int, AnalogInputSettings>{});

  bool get hasAnalog => controlBlocks.any((b) => b.groups.any((r) => r.hasAnalog));
  List<int> get analogChannels => (controlBlocks.expand((b) => b.groups).expand((r) => r.effectiveConditions).where((c) => c.isAnalog).map((c) => c.analog!.channel).toSet().toList()..sort());

  bool get requiresAnalogFormat => hasAnalog || _analogInputs.isNotEmpty;
  AnalogInputSettings? analogInput(int channel) => _analogInputs[channel];

  void removeAnalogInput(int channel) { _analogInputs.remove(channel); }

  void setAnalogInput(AnalogInputSettings settings) {
    settings.validate();
    _analogInputs[settings.channel] = settings;
    // A channel has one engineering unit. Numerical thresholds stay unchanged.
    for (final r in controlBlocks.expand((b) => b.groups)) {
      for (final c in r.effectiveConditions) {
        final a = c.analog;
        if (!c.isAnalog || a == null || a.channel != settings.channel) continue;
        c.analog = AnalogCondition(channel: a.channel, op: a.op, low: a.low,
          high: a.high, hysteresis: a.hysteresis, unit: settings.unit);
      }
    }
  }

  String analogUnit(int channel) {
    final settings = analogInput(channel);
    if (settings != null) return settings.unit;
    final units = controlBlocks.expand((b) => b.groups).expand((r) => r.effectiveConditions).where((c) => c.isAnalog && c.analog!.channel == channel).map((c) => c.analog!.unit).where((u) => u.isNotEmpty).toSet();
    return units.length == 1 ? units.single : "";
  }

  bool get hasRtc => controlBlocks.any((b) => b.groups.any((r) => r.hasRtc));

  Iterable<(int, bool, bool)> get _signals sync* {
    for (final block in controlBlocks) {
      for (final rule in block.groups) {
        for (final c in rule.effectiveConditions) {
          if (!c.isStartup && !c.isRtc && !c.isAnalog) yield (c.inputIndex, false, false);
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
    final v = version ?? (requiresAnalogFormat ? 5 : hasIqM ? 4 : hasRtc ? 3 : 2);
    if (_analogInputs.isNotEmpty && v < 5) throw const FormatException('Analog ayarlar format 5 gerektirir.');
    for (final entry in _analogInputs.entries) {
      entry.value.validate();
      if (entry.key != entry.value.channel) throw const FormatException('Geçersiz analog kanal.');
    }
    for (final b in controlBlocks) {
      for (final r in b.groups) {
        for (final c in r.effectiveConditions) {
          if (!c.isAnalog) continue;
          if (v < 5 || c.analog == null || c.trigger != ConditionTrigger.highLevel || c.negated || !c.expectedState) throw const FormatException("Geçersiz analog koşulu.");
          c.analog!.validate();
          final settings = analogInput(c.analog!.channel);
          if (settings != null && c.analog!.unit != settings.unit) {
            throw const FormatException('Analog koşulun birimi kanal ayarıyla aynı olmalı.');
          }
        }
        if (r.hasAnalog && r.actions.any((a) => a.virtualStart || ControlAction.counterTypes.contains(a.type))) {
          throw const FormatException("Analog koşulda sayaç ve sanal başlangıç kullanılamaz; M üzerinden ayrı kural kullanın.");
        }
      }
    }
    for (final s in _signals) {
      final id = s.$1;
      final valid = s.$2
          ? SignalRef.isTarget(id, physical: v >= 4 ? 4 : 32)
          : SignalRef.isSource(id, optional: s.$3, physical: v >= 4 ? 4 : 32);
      if (!valid || (v < 4 && (SignalRef.isMarker(id) || SignalRef.isQSource(id)))) {
        throw FormatException('Geçersiz I/Q/M adresi: $id (format $v)');
      }
    }
  }

  /// Device transfer preflight, separate from ordinary draft save and simulation.
  /// Firmware remains the final authority for executable programs.
  void validateForTransfer() {
    final rules = controlBlocks.expand((b) => b.groups).toList();
    if (rules.isEmpty) {
      throw const FormatException('Programda en az bir kural olmalı.');
    }
    final ids = <String>{};
    for (var i = 0; i < rules.length; i++) {
      final rule = rules[i];
      final label = 'Kural ${i + 1}';
      if (rule.id.isEmpty || !ids.add(rule.id)) {
        throw FormatException('$label: Kural kimliği geçersiz veya tekrar ediyor.');
      }
      if (rule.effectiveConditionCount == 0 ||
          rule.conditionGroups.any((g) => g.conditions.isEmpty)) {
        throw FormatException('$label: EĞER koşulu eksik.');
      }
      if (rule.actions.isEmpty) {
        throw FormatException('$label: İSE işlemi eksik.');
      }
      if (rule.onDelayMs < 0 || rule.offDelayMs < 0) {
        throw FormatException('$label: Gecikme değeri negatif olamaz.');
      }
    }
    validateSignals();
    if (requiresAnalogFormat) {
      if (_analogInputs.keys.any((c) => c != 1) ||
          analogChannels.any((c) => c != 1)) {
        throw const FormatException('Cihaz yalnızca A1 analog girişini destekliyor.');
      }
      if (analogInput(1) == null) {
        throw const FormatException(
          'A1 ölçeklendirme ayarı eksik. Editörde Analog giriş ayarları bölümünden giriş tipi, minimum, maksimum ve birimi tanımlayın.');
      }
    }
  }

  Map<String, dynamic> toJson() => {
        'formatVersion': requiresAnalogFormat ? 5 : hasIqM ? 4 : hasRtc ? 3 : 2,
        'name': name,
        if (_analogInputs.isNotEmpty) 'analogInputs': [for (final k in (_analogInputs.keys.toList()..sort())) _analogInputs[k]!.toJson()],
        'steps': steps.map((step) => step.toJson()).toList(),
        'controlBlocks':
            controlBlocks.map((block) => block.toJson()).toList(),
      };

  factory ControlProgram.fromJson(Map<String, dynamic> json) {
    final version = json['formatVersion'];

    if (version != 1 && version != 2 && version != 3 && version != 4 && version != 5) {
      throw FormatException(
        'Unsupported program format version: $version',
      );
    }

    final settings = <int, AnalogInputSettings>{};
    final rawSettings = json['analogInputs'];
    if (rawSettings != null) {
      if (version != 5 || rawSettings is! List || rawSettings.length > 8) {
        throw const FormatException('Geçersiz analog giriş ayarları.');
      }
      for (final item in rawSettings) {
        if (item is! Map<String, dynamic>) throw const FormatException('Geçersiz analog giriş ayarı.');
        final config = AnalogInputSettings.fromJson(item);
        if (settings.containsKey(config.channel)) throw const FormatException('Tekrarlanan analog kanal.');
        settings[config.channel] = config;
      }
    }
    final program = ControlProgram(
      analogInputs: settings,
      name: json['name'] as String,

      steps: ((json['steps'] as List?) ?? [])
          .map(
            (item) => ProgramStep.fromJson(
              Map<String, dynamic>.from(item as Map),
            ),
          )
          .toList(),

      controlBlocks: version == 2 || version == 3 || version == 4 || version == 5
          ? ((json['controlBlocks'] as List?) ?? [])
              .map(
                (item) => ControlBlock.fromJson(
                  Map<String, dynamic>.from(item as Map),
                ),
              )
              .toList()
          : [],
    );
    if (version != 3 && version != 4 && version != 5 && program.hasRtc) {
      throw const FormatException('RTC requires formatVersion 3');
    }
    program.validateSignals(version: version as int);
    return program;
  }
}
