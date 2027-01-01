import '../models/signal_ref.dart';
import '../models/analog_condition.dart';
import '../models/analog_input_settings.dart';

import 'dart:ffi';
import 'package:ffi/ffi.dart';

import '../models/control_program.dart';
import '../models/rtc_simulation.dart';
import 'lynra_plc_ffi.dart';
import 'lynra_plc_converter.dart';

class LynraNativeEngine {
  final LynraPlcFfi _plc = LynraPlcFfi();
  late final Pointer<Void> _engine;
  bool _disposed = false;
  late final bool _hasRtc;
  late final bool _hasAnalog;
  Pointer<LynraAnalogFrameNative>? _analogFrame;
  int? scaleAnalog(AnalogInputSettings settings, int raw) {
    if (_disposed) throw StateError('PLC engine disposed');
    settings.validate();
    if (!settings.acceptsRaw(raw)) return null;
    return _plc.scaleAnalogRaw(settings.type.index, raw, settings.engineeringMin, settings.engineeringMax);
  }
  int get analogFaultMask => _hasAnalog && !_disposed ? _plc.analogFaultMask(_engine) : 0;
  Pointer<LynraRtcNowNative>? _rtcNow;
  Pointer<LynraRtcLocationNative>? _rtcLocation;
  int get rtcFaultMask => _hasRtc && !_disposed ? _plc.rtcFaultMask(_engine) : 0;
  void _freeRtc() {
    final now = _rtcNow, location = _rtcLocation;
    if (now != null) calloc.free(now);
    if (location != null) calloc.free(location);
    if (_analogFrame != null) calloc.free(_analogFrame!);
    _analogFrame = null;
    _rtcNow = null;
    _rtcLocation = null;
  }

  LynraNativeEngine(ControlProgram program) {
    _hasRtc = program.hasRtc;
    _hasAnalog = program.hasAnalog;
    _engine = _plc.createEngine();

    if (_engine == nullptr) {
      throw StateError('PLC engine creation failed');
    }

    try {
      if (program.hasIqM) _plc.getMarkers(_engine);
      final rules = LynraPlcConverter.collectRules(program);
      final buffer = calloc<LynraRule>(rules.length == 0 ? 1 : rules.length);

      try {
        for (var i = 0; i < rules.length; i++) {
          LynraPlcConverter.writeRule(
            rules[i],
            (buffer + i).ref,
            i + 1,
          );
        }

        if (_hasRtc || _hasAnalog) {
          final count = rules.fold<int>(0, (n, r) =>
              n + r.effectiveConditions.where((c) => c.isRtc).length);
          final bindings = calloc<LynraRtcBindingNative>(count == 0 ? 1 : count);
          final analogCount = rules.fold<int>(0, (n,r) => n + r.effectiveConditions.where((c) => c.isAnalog).length);
          final analogBindings = calloc<LynraAnalogBindingNative>(analogCount == 0 ? 1 : analogCount);
          try {
            var index = 0, ai = 0;
            for (var r = 0; r < rules.length; r++) {
              final conditions = rules[r].effectiveConditions.toList();
              for (var c = 0; c < conditions.length; c++) {
                if (conditions[c].isAnalog) {
                  final a = conditions[c].analog!;
                  final target = (analogBindings + ai++).ref;
                  target.ruleIndex = r;
                  target.conditionIndex = c;
                  target.channel = a.channel;
                  target.op = a.op.index;
                  target.low = a.low;
                  target.high = a.high;
                  target.hysteresis = a.hysteresis;
                }
                if (conditions[c].isRtc) {
                  LynraPlcConverter.writeRtcBinding(
                      conditions[c], (bindings + index++).ref, r, c);
                }
              }
            }
            final loaded = _hasAnalog
                ? _plc.loadRulesEx(_engine, buffer, rules.length, bindings, count, analogBindings, analogCount)
                : _plc.loadRulesRtc(_engine, buffer, rules.length, bindings, count);
            if (!loaded) {
              throw StateError('RTC rule loading failed');
            }
          } finally {
            calloc.free(bindings);
            calloc.free(analogBindings);
          }
          if (_hasAnalog) _analogFrame = calloc<LynraAnalogFrameNative>();
          _rtcNow = calloc<LynraRtcNowNative>();
          _rtcLocation = calloc<LynraRtcLocationNative>();
        } else if (!_plc.loadRules(_engine, buffer, rules.length)) {
          throw StateError('PLC rule loading failed');
        }
      } finally {
        calloc.free(buffer);
      }
    } catch (_) {
      _freeRtc();
      _plc.destroyEngine(_engine);
      rethrow;
    }
  }

  bool signalStartup() {
    if (_disposed) throw StateError('PLC engine disposed');
    return _plc.signalStartup(_engine);
  }

  void scan({required int nowMs, required Map<int, bool> inputs,
      DateTime? civilTime, SimulationLocation? location, Map<int, int> analogValues = const {}}) {
    if (_disposed) throw StateError('PLC engine disposed');

    var inputMask = 0;

    for (final entry in inputs.entries) {
      if (entry.value && entry.key >= 1 && entry.key <= 32) {
        inputMask |= 1 << (entry.key - 1);
      }
    }

    bool ok;
    if (_hasRtc || _hasAnalog) {
      final n = _rtcNow!.ref;
      n.valid = civilTime != null && civilTime.year >= 2000 && civilTime.year <= 2099;
      if (civilTime != null && n.valid) {
        n.date.year = civilTime.year;
        n.date.month = civilTime.month;
        n.date.day = civilTime.day;
        n.secondOfDay = civilTime.hour * 3600 + civilTime.minute * 60 + civilTime.second;
      }
      _writeLocation(location);
      if (_hasAnalog) {
        final frame = _analogFrame!.ref;
        frame.validMask = 0;
        for (var i = 1; i <= 8; i++) {
          final value = analogValues[i];
          frame.values[i - 1] = value ?? 0;
          if (value != null && value.abs() <= analogLimit) frame.validMask |= 1 << (i - 1);
        }
        ok = _plc.scanEx(_engine, nowMs, inputMask, _rtcNow!, _rtcLocation!, _analogFrame!);
      } else {
        ok = _plc.scanRtc(_engine, nowMs, inputMask, _rtcNow!, _rtcLocation!);
      }
    } else {
      ok = _plc.scan(_engine, nowMs, inputMask);
    }
    if (!ok) throw StateError('PLC scan failed');
  }

  void _writeLocation(SimulationLocation? location) {
    final target = _rtcLocation!.ref;
    target.valid = location?.valid ?? false;
    target.latitude = target.valid ? location!.latitude : 0;
    target.longitude = target.valid ? location!.longitude : 0;
    target.offsetMinutes = target.valid ? location!.offsetMinutes : 0;
  }

  ({int sunrise, int sunset})? solarTimes(DateTime civil, SimulationLocation? location) {
    if (_disposed || !_hasRtc || location == null || !location.valid ||
        civil.year < 2000 || civil.year > 2099) return null;
    final native = calloc<LynraRtcLocationNative>();
    try {
      native.ref.latitude = location.latitude;
      native.ref.longitude = location.longitude;
      native.ref.offsetMinutes = location.offsetMinutes;
      native.ref.valid = true;
      return _plc.solarTimes(native, civil);
    } finally {
      calloc.free(native);
    }
  }

  bool output(int index) {
    if (_disposed) throw StateError('PLC engine disposed');
    if (SignalRef.isMarker(index)) {
      return (_plc.getMarkers(_engine) & (1 << (index - 97))) != 0;
    }
    if (index < 1 || index > 32) return false;

    return (_plc.getOutputs(_engine) & (1 << (index - 1))) != 0;
  }
int? counterValue(int ruleIndex, int actionIndex) {
  if (_disposed) {
    throw StateError('PLC engine disposed');
  }

  return _plc.getCounter(
    _engine,
    ruleIndex,
    actionIndex,
  );
}
({int cv, int total})? hoursValue(
  int ruleIndex,
  int actionIndex,
) {
  if (_disposed) {
    throw StateError('PLC engine disposed');
  }

  return _plc.getHours(
    _engine,
    ruleIndex,
    actionIndex,
  );
}
int? thresholdValue(int ruleIndex, int actionIndex) {
  if (_disposed) {
    throw StateError('PLC engine disposed');
  }

  return _plc.getThreshold(
    _engine,
    ruleIndex,
    actionIndex,
  );
}
  void dispose() {
    if (_disposed) return;
    _disposed = true;
    _freeRtc();
    _plc.destroyEngine(_engine);
  }
}
