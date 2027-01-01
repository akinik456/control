import '../models/signal_ref.dart';
import 'dart:async';
import 'package:flutter/material.dart';
import 'package:firebase_database/firebase_database.dart';
import 'package:firebase_auth/firebase_auth.dart';

import '../services/cloud_device_service.dart';

import 'dart:convert';
import 'package:cloud_firestore/cloud_firestore.dart';
import '../models/control_program.dart';
import '../models/analog_input_settings.dart';
import '../models/control_block.dart';

class CloudLiveMonitorPage extends StatefulWidget {
  final String deviceId;
  final String deviceName;

  const CloudLiveMonitorPage({
    super.key,
    required this.deviceId,
    required this.deviceName,
  });

  @override
  State<CloudLiveMonitorPage> createState() =>
      _CloudLiveMonitorPageState();
}

class _CloudLiveMonitorPageState
    extends State<CloudLiveMonitorPage> with WidgetsBindingObserver {
  bool _busy = false, _heartbeat = false, _foreground = true;
  bool _readingProgram = false;
  int _lastHeartbeat = 0;
  String? _commandMessage;
  Map? _live;
  StreamSubscription<DatabaseEvent>? _liveSubscription;
  bool get _fresh {
    final seen = _live?['lastSeen'];
    final offset = _serverTimeOffset;
    if (seen is! num || offset == null) return false;
    final age = DateTime.now().millisecondsSinceEpoch + offset - seen;
    return age >= -1000 && age < 30000;
  }
  @override
  void didChangeAppLifecycleState(AppLifecycleState state) {
    _foreground = state == AppLifecycleState.resumed;
    if (!_foreground) _heartbeat = false;
  }
  Future<void> _command(String type, {bool? value, int? index}) async {
    if (!mounted || _busy || !_fresh || !_foreground || _serverTimeOffset == null) return;
    setState(() { _busy = true; _commandMessage = null; });
    try {
      await CloudDeviceService.instance.sendManualCommand(widget.deviceId, type, value: value, index: index, serverOffset: _serverTimeOffset!);
      if (!mounted) return;
      if (type == 'MANUAL') _heartbeat = value == true && _foreground;
      if (type != 'HEARTBEAT') _commandMessage = 'Komut uygulandı.';
    } catch (e) {
      _heartbeat = false;
      _commandMessage = 'Komut onaylanamadı: $e';
    } finally {
      _lastHeartbeat = DateTime.now().millisecondsSinceEpoch;
      if (mounted) setState(() => _busy = false);
    }
  }

  Future<void> _readCurrentProgram() async {
    final uid = FirebaseAuth.instance.currentUser?.uid;
    final offset = _serverTimeOffset;
    if (!mounted || uid == null || offset == null || !_fresh ||
        _busy || _readingProgram || !_foreground) return;
    setState(() => _readingProgram = true);
    try {
      final program = await CloudDeviceService.instance
          .readCurrentDeviceProgram(widget.deviceId, serverOffset: offset);
      if (!mounted || FirebaseAuth.instance.currentUser?.uid != uid ||
          ModalRoute.of(context)?.isCurrent != true) return;
      _heartbeat = false;
      Navigator.of(context).pop(program);
    } catch (error) {
      if (!mounted || FirebaseAuth.instance.currentUser?.uid != uid) return;
      ScaffoldMessenger.of(context).showSnackBar(
        SnackBar(content: Text(CloudDeviceService.programReadError(error, true))),
      );
    } finally {
      if (mounted) setState(() => _readingProgram = false);
    }
  }

  Widget _analogCard(Map raw, bool online, int? state) {
    final a = raw['analogA1'];
    final configured = a is Map && a['version'] == 1 && a['configured'] == true;
    if (!configured && _deviceProgram?.requiresAnalogFormat != true) return const SizedBox.shrink();
    String message = 'Analog ölçüm bekleniyor';
    String value = '—';
    if (!online) {
      message = 'Cihaz çevrimdışı';
    } else if (state == 3) {
      message = 'Program testi — test sinyali buluta aktarılmaz';
    } else if (configured && a is Map) {
      try {
        final type = a['type'], decimals = a['decimals'];
        final lo = a['minimum'], hi = a['maximum'], unit = a['unit'];
        if (type is! int || type < 0 || type > 1 || decimals is! int ||
            lo is! int || hi is! int || unit is! String) throw const FormatException('A1');
        final settings = AnalogInputSettings(type: AnalogInputType.values[type],
          engineeringMin: lo, engineeringMax: hi, unit: unit, decimals: decimals);
        settings.validate();
        message = settings.summary;
        final sample = a['raw'], scaled = a['scaled'];
        if (a['ready'] != true) {
          message += '\nFiziksel ölçüm hazır değil';
        } else if (a['present'] != true || a['valid'] != true ||
            sample is! int || scaled is! int || !settings.acceptsRaw(sample) ||
            scaled.abs() > 1000000000000000) {
          message += '\nAnalog sinyal geçersiz';
        } else {
          message += '\n${settings.rawText(sample)} ${settings.rawUnit}';
          value = '${settings.formatValue(scaled)} ${settings.unit}'.trim();
        }
      } catch (_) { message = 'Analog ölçüm bilgisi geçersiz'; }
    }
    return Card(child: ListTile(title: const Text('Analog giriş A1'),
      subtitle: Text(message), trailing: Text(value)));
  }

  Object? _liveError;
  bool _liveReceived = false;
	StreamSubscription<DatabaseEvent>? _actionSubscription;
  Object? _actionError;
  Object? _actionRaw;
  Timer? _timer;
StreamSubscription<int>? _offsetSubscription;
int? _serverTimeOffset;

StreamSubscription<DocumentSnapshot<Map<String, dynamic>>>?
    _programSubscription;

ControlProgram? _deviceProgram;
String? _programId;
String? _programError;
  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
_watchDeviceProgram();
    _liveSubscription = CloudDeviceService.instance.watchLiveData(widget.deviceId).listen((event) {
      if (!mounted) return;
      final raw = event.snapshot.value;
      setState(() { _live = raw is Map ? raw : null; _liveReceived = true; _liveError = null; });
    }, onError: (Object e) {
      if (!mounted) return;
      setState(() { _live = null; _liveError = e; _heartbeat = false; });
    });
    _actionSubscription = CloudDeviceService.instance.watchActionData(widget.deviceId).listen((event) {
      if (!mounted) return;
      setState(() { _actionRaw = event.snapshot.value; _actionError = null; });
    }, onError: (Object e) {
      if (!mounted) return;
      setState(() { _actionRaw = null; _actionError = e; });
    });
_offsetSubscription = CloudDeviceService.instance
    .watchServerTimeOffset()
    .listen(
  (offset) {
    if (!mounted) return;

    setState(() => _serverTimeOffset = offset);

    
  },
  onError: (Object error) {
    if (!mounted) return;

    setState(() => _serverTimeOffset = null);
    
  },
);
    _timer = Timer.periodic(
      const Duration(seconds: 1),
      (_) {
        if (!mounted) return;
        if (!_fresh || !_foreground || ModalRoute.of(context)?.isCurrent != true) _heartbeat = false;
        if (_heartbeat && !_busy && DateTime.now().millisecondsSinceEpoch - _lastHeartbeat >= 10000) {
          if (_live?['manual'] == true) { _command('HEARTBEAT'); }
          else { _heartbeat = false; }
        }
        setState(() {});
      },
    );
  }

  @override
void dispose() {
  WidgetsBinding.instance.removeObserver(this);
  _heartbeat = false;
  _liveSubscription?.cancel();
  _actionSubscription?.cancel();
  _timer?.cancel();
  _offsetSubscription?.cancel();
	_programSubscription?.cancel();
  super.dispose();
}

  String _stateText(int? state) => switch (state) {
    0 => 'STOP',
    1 => 'PROGRAMMING',
    2 => 'RUN',
    _ => '—',
  };
String _seconds(int ms) =>
    '${(ms / 1000).toStringAsFixed(3)} sn';

String _hours(int ms) =>
    '${ms ~/ 3600000}sa '
    '${(ms % 3600000) ~/ 60000}dk '
    '${(ms % 60000) ~/ 1000}sn';


String _formatActionValue(
  int id,
  int value,
  ControlAction action,
) {
  return switch (id) {
    7 => 'CV: $value',
    9 => 'Geçen süre: ${_seconds(value)}',
    14 => 'Darbe: $value',
    31 => switch (value) {
        0 => 'Bekliyor',
        1 => 'Çalışıyor',
        2 => 'Tamamlandı',
        _ => 'Durum: $value',
      },
    32 => 'CV: ${_hours(value)}',
    33 => 'Toplam: ${_hours(value)}',
    34 => 'Son ölçüm: $value darbe'
    '${action.thresholdGateMs > 0 ? " • ${(value * 1000 / action.thresholdGateMs).toStringAsFixed(2)} Hz" : ""}',
    35 => 'Çıkış: ${value == 0 ? "OFF" : "ON"}',
    36 => 'Kalan süre: ${_seconds(value)}',
    37 => 'Rastgele bekleme: ${value == 0 ? "OFF" : "ON"}',
    38 => 'Sürekli ON: ${value == 0 ? "OFF" : "ON"}',
    _ => 'Alan $id: $value',
  };
}
dynamic _indexedValue(dynamic data, int index) {
  if (data is List) {
    return index >= 0 && index < data.length
        ? data[index]
        : null;
  }

  if (data is Map) {
    return data['$index'] ?? data[index];
  }

  return null;
}
Widget _actionCards(bool online) {
      if (_actionError != null) {
        return const Text('Fonksiyon verileri okunamadı.');
      }

      if (!online) {
        return const Text('Cihaz çevrimdışı.');
      }

      final raw = _actionRaw;

      if (raw is! Map) {
        return const Text('Fonksiyon verileri bekleniyor...');
      }

      final lastSeen = (raw['lastSeen'] as num?)?.toInt();
      final offset = _serverTimeOffset;

      if (lastSeen == null || offset == null) {
        return const Text('Fonksiyon verileri bekleniyor...');
      }

      final age = DateTime.now().millisecondsSinceEpoch +
          offset - lastSeen;

      if (age < -1000 || age >= 30000) {
        return const Text('Güncel fonksiyon verisi bekleniyor...');
      }
if (_programError != null) {
  return Text(_programError!);
}

if (_deviceProgram == null ||
    _programId == null ||
    raw['programId'] != _programId) {
  return const Text(
    'Program senkronizasyonu bekleniyor...',
  );
}
      final ruleCount = (raw['ruleCount'] as num?)?.toInt() ?? 0;
      final rules = raw['rules'];
			
			
      if (ruleCount == 0) {
        return const Text('Programda fonksiyon yok.');
      }

      if (rules is! Map && rules is! List) {
        return const Text('Fonksiyon verileri bekleniyor...');
      }

      final theme = Theme.of(context);
      final cards = <Widget>[];
final programRules = _deviceProgram!.controlBlocks
    .expand((block) => block.groups)
    .toList();
      for (var r = 1; r <= ruleCount; r++) {
        final rule = _indexedValue(rules, r);

if (rule is! Map && rule is! List) continue;

        for (var a = 1; a <= 16; a++) {
          final action = _indexedValue(rule, a);

          if (action is! Map) continue;
					
					if (r > programRules.length) continue;

final programRule = programRules[r - 1];

if (a > programRule.actions.length) continue;

final programAction = programRule.actions[a - 1];
final params = _parameters(programRule, programAction);

          
          final status = (action['status'] as num?)?.toInt();
          final rawValues = action['values'];
          final values = <int, int>{};

          if (rawValues is Map) {
            for (final entry in rawValues.entries) {
              final id = int.tryParse(entry.key.toString());
              final value = entry.value;

              if (id != null && value is num) {
                values[id] = value.toInt();
              }
            }
          }
else if (rawValues is List) {
  for (var i = 0; i < rawValues.length; i++) {
    final value = rawValues[i];

    if (value is num) {
      values[i] = value.toInt();
    }
  }
}
          cards.add(
            Card(
              margin: const EdgeInsets.symmetric(vertical: 5),
              child: Padding(
                padding: const EdgeInsets.all(12),
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Text(
                      '${SignalRef.targetLabel(programAction.outputIndex)} • '
'${_functionName(programAction)}',
                      style: theme.textTheme.titleMedium?.copyWith(
                        fontWeight: FontWeight.bold,
                      ),
                    ),
                    Text(
                      'Kural $r / Fonksiyon $a',
                      style: theme.textTheme.bodySmall,
                    ),
										if (params.isNotEmpty) ...[
  const SizedBox(height: 6),
  Wrap(
    spacing: 12,
    runSpacing: 4,
    children: [
      for (final p in params)
        Text(
          p,
          style: theme.textTheme.bodySmall,
        ),
    ],
  ),
],
                    const Divider(height: 16),
                    if (status == 2)
                      const Text('Çalışma değeri yok.')
                    else ...[
                      Wrap(
                        spacing: 16,
                        runSpacing: 4,
                        children: [
                          for (final e in values.entries)
                            if (e.key != 31 && e.key != 35)
                              Text(
                                _formatActionValue(e.key, e.value, programAction),
                                style: theme.textTheme.titleMedium
                                    ?.copyWith(
                                  color: theme.colorScheme.primary,
                                  fontWeight: FontWeight.bold,
                                ),
                              ),
                        ],
                      ),
                      const SizedBox(height: 4),
                      Wrap(
                        spacing: 12,
                        runSpacing: 4,
                        children: [
                          if (values.containsKey(31))
                            Text(
                              _formatActionValue(31, values[31]!, programAction),
                            ),
                          if (values.containsKey(35))
                            Text(
                              _formatActionValue(35, values[35]!, programAction),
                              style: TextStyle(
                                color: values[35] != 0
                                    ? Colors.green
                                    : null,
                                fontWeight: FontWeight.bold,
                              ),
                            ),
                        ],
                      ),
                    ],
                  ],
                ),
              ),
            ),
          );
        }
      }

      return Column(
  crossAxisAlignment: CrossAxisAlignment.stretch,
  children: [
    Text('Program: ${_deviceProgram!.name}'),
    const SizedBox(height: 8),
    ...cards,
  ],
);
}
  Widget _signals(String prefix, int? mask, int count, int allowed, bool enabled) {
    return Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
      for (var i = 0; i < count; i++)
        Padding(padding: const EdgeInsets.symmetric(vertical: 4), child: FilterChip(
          label: Text('$prefix${i + 1}  ${mask == null ? "—" : (mask & (1 << i)) != 0 ? "ON" : "OFF"}'),
          selected: mask != null && (mask & (1 << i)) != 0,
          selectedColor: (prefix == 'I' ? Colors.green : Colors.blue).withValues(alpha: .25),
          onSelected: enabled && !_busy && mask != null && (allowed & (1 << i)) != 0
            ? (on) => _command(prefix == 'I' ? 'SET_INPUT' : 'SET_OUTPUT', index: i, value: on) : null,
        )),
    ]);
  }
void _watchDeviceProgram() {
  _programSubscription = CloudDeviceService.instance
      .watchDeviceProgram(widget.deviceId)
      .listen(
    (snapshot) {
      if (!mounted) return;

      try {
        final data = snapshot.data();

        if (data == null) {
          setState(() {
            _deviceProgram = null;
            _programId = null;
            _programError = null;
          });
          return;
        }

        final id = data['programId'];
        final json = data['programJson'];

        if (id is! String ||
            !RegExp(r'^[a-f0-9]{64}$').hasMatch(id) ||
            json is! String) {
          throw const FormatException(
            'Invalid program document',
          );
        }

        if (_programId == id && _deviceProgram != null)
          return;

        final program = ControlProgram.fromJson(
          jsonDecode(json) as Map<String, dynamic>,
        );

        setState(() {
          _deviceProgram = program;
          _programId = id;
          _programError = null;
        });

        debugPrint(
          'CLOUD PROGRAM OK: ${program.name} ID=$id',
        );

      } catch (e) {
        setState(() {
          _deviceProgram = null;
          _programId = null;
          _programError = 'Program okunamadı.';
        });
      }
    },
    onError: (Object error) {
      if (!mounted) return;

      setState(() {
        _deviceProgram = null;
        _programId = null;
        _programError = 'Program bilgisine erişilemedi.';
      });
    },
  );
}
  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);

    return Scaffold(
      appBar: AppBar(
        title: Text(widget.deviceName),
      ),
      body: Builder(
        builder: (context) {
          if (_liveError != null) {
            return Center(
              child: Text(
                'Veri okunamadı: $_liveError',
              ),
            );
          }

          if (!_liveReceived) {
            return const Center(
              child: CircularProgressIndicator(),
            );
          }

          final raw = _live;

          if (raw is! Map) {
            return const Center(
              child: Text('Cihazdan veri bekleniyor...'),
            );
          }

          final state = (raw['state'] as num?)?.toInt();
          final inputs = (raw['inputs'] as num?)?.toInt();
          final outputs = (raw['outputs'] as num?)?.toInt();
          final manual = raw['manual'] as bool?;
          final lastSeen = (raw['lastSeen'] as num?)?.toInt();

          final offset = _serverTimeOffset;

final age = lastSeen == null || offset == null
    ? null
    : DateTime.now().millisecondsSinceEpoch +
        offset - lastSeen;

final online = age != null &&
    age >= -1000 &&
    age < 30000;



          final ic = raw['inputCount'];
          final oc = raw['outputCount'];
          final im = raw['cloudInputMask'];
          final om = raw['cloudOutputMask'];
          final hasPermissions = ic is int && ic >= 0 && ic <= 32 && oc is int && oc >= 0 && oc <= 32 && im is int && om is int;
          final canControl = online && hasPermissions && (im != 0 || om != 0) && (state == 0 || state == 2);
          return ListView(
            padding: const EdgeInsets.all(16),
            children: [
              Row(
                children: [
                  const Icon(Icons.cloud_outlined),
                  const SizedBox(width: 8),
                  Expanded(
                    child: Text(widget.deviceId),
                  ),
                  Text(
                    offset == null
    ? 'SYNC...'
    : online ? 'ONLINE' : 'OFFLINE',
                    style: TextStyle(
                      color: offset == null
    ? Colors.orange
    : online ? Colors.green : Colors.red,
                      fontWeight: FontWeight.bold,
                    ),
                  ),
                ],
              ),
              const SizedBox(height: 12),
              OutlinedButton.icon(
                onPressed: online && (state == 0 || state == 2) &&
                    !_busy && !_readingProgram && _foreground ? _readCurrentProgram : null,
                icon: _readingProgram
                    ? const SizedBox(width: 18, height: 18,
                        child: CircularProgressIndicator(strokeWidth: 2))
                    : const Icon(Icons.cloud_download_outlined),
                label: Text(_readingProgram ? 'Program alınıyor...' : 'Cihazdan Program Al'),
              ),
              const Divider(height: 28),
              ListTile(
                contentPadding: EdgeInsets.zero,
                title: const Text('Cihaz durumu'),
                trailing: Text(
                  _stateText(state),
                  style: theme.textTheme.titleMedium?.copyWith(
                    color: online && state == 2
                        ? Colors.green
                        : null,
                  ),
                ),
              ),
              SwitchListTile(
                contentPadding: EdgeInsets.zero,
                title: Text(manual == true ? 'Manuel I/O' : 'Fiziksel I/O'),
                value: manual == true,
                onChanged: canControl && _foreground && !_busy && manual != null ? (v) => _command('MANUAL', value: v) : null,
              ),
              SizedBox(height: 4, child: _busy ? const LinearProgressIndicator() : null),
              Text(_commandMessage ?? ""),
              const Divider(height: 28),
              Row(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Expanded(
                    child: Column(
                      children: [
                        Text(
                          'Girişler',
                          style: theme.textTheme.titleMedium,
                        ),
                        _signals('I', online ? inputs : null, hasPermissions ? ic as int : 4, hasPermissions ? im as int : 0, canControl && manual == true),
                      ],
                    ),
                  ),
                  const SizedBox(width: 12),
                  Expanded(
                    child: Column(
                      children: [
                        Text(
                          'Çıkışlar',
                          style: theme.textTheme.titleMedium,
                        ),
                        _signals('Q', online ? outputs : null, hasPermissions ? oc as int : 4, hasPermissions ? om as int : 0, canControl && manual == true),
                      ],
                    ),
                  ),
                ],
              ),
              _analogCard(raw, online, state),
              const Divider(height: 28),
              Text(
  age == null
      ? 'Son güncelleme: —'
      : 'Son güncelleme: ${age < 0 ? 0 : age ~/ 1000} sn önce',
),
              if (!online && offset != null)
                const Text(
                  'Cihaz çevrimdışı. Durum ve giriş modu son alınan verilerdir.',
                ),
								const Divider(height: 28),
Text(
  'Fonksiyonlar',
  style: theme.textTheme.titleMedium,
),
const SizedBox(height: 8),
_actionCards(online),
              const SizedBox(height: 12),
              const Row(
                children: [
                  Icon(Icons.lock_outline, size: 16),
                  SizedBox(width: 8),
                  Text('Yalnızca izinli I/O kontrol edilebilir'),
                ],
              ),
            ],
          );
        },
      ),
    );
  }
	String _functionName(ControlAction a) => switch (a.type) {
    ControlActionType.setOutput => a.outputState ? 'ON' : 'OFF',
    ControlActionType.setLatch => 'SET',
    ControlActionType.resetLatch => 'RESET',
    ControlActionType.toggleOutput => 'TOGGLE',
    ControlActionType.onDelay => 'Açma Gecikmesi',
    ControlActionType.offDelay => 'Kapanma Gecikmesi',
    ControlActionType.onOffDelay => 'Açma / Kapanma Gecikmesi',
    ControlActionType.wipingRelay => 'Darbe Rölesi',
    ControlActionType.edgeWipingRelay => 'Kenar Tetiklemeli Darbe Rölesi',
    ControlActionType.asynchronousPulse => 'Asenkron Darbe Üreteci',
    ControlActionType.randomGenerator => 'Rastgele Üreteç',
    ControlActionType.stairwayTimer => 'Merdiven Otomatiği',
    ControlActionType.multipleFunctionTimer => 'Çok İşlevli Anahtar',
    ControlActionType.stopwatchTimer => 'Kronometre',
    ControlActionType.upDownCounter => 'İleri / Geri Sayıcı',
    ControlActionType.hoursCounter => 'Çalışma Saati Sayacı',
    ControlActionType.thresholdTrigger => 'Frekans Eşik Tetikleyici',
    _ => 'Eski fonksiyon (${a.type.name})',
  };
List<String> _parameters(ControlConditionGroup rule, ControlAction a) {
    final edge = rule.conditions.length == 1 &&
        (rule.conditions.first.trigger == ConditionTrigger.risingEdge ||
         rule.conditions.first.trigger == ConditionTrigger.fallingEdge);
    final th = 'TH: ${_seconds(a.timerTHMs)}';
    final tl = 'TL: ${_seconds(a.timerTLMs)}';
    final t = 'T: ${_seconds(a.timerTMs)}';
    final reset = 'RESET: ${a.resetInputIndex == 0 ? "YOK" : "I${a.resetInputIndex}"}';
    final warning = ['T!: ${_seconds(a.timerWarningBeforeMs)}', 'T!L: ${_seconds(a.timerWarningOffMs)}'];
    return switch (a.type) {
      ControlActionType.onOffDelay => [th, edge ? 'TA: ${_seconds(a.timerTLMs)}' : tl, reset],
      ControlActionType.wipingRelay => [t],
      ControlActionType.edgeWipingRelay => [th, tl, 'N: ${a.timerN}', if (a.timerTHRandom) 'TH rastgele', if (a.timerTLRandom) 'TL rastgele'],
      ControlActionType.asynchronousPulse || ControlActionType.randomGenerator => [th, tl],
      ControlActionType.stairwayTimer => [t, ...warning],
      ControlActionType.multipleFunctionTimer => [t, tl, ...warning],
      ControlActionType.stopwatchTimer => [t, reset],
      ControlActionType.upDownCounter => ['Sayma: I${a.counterInputIndex}', 'Yön: I${a.directionInputIndex}', reset, 'Başlangıç: ${a.counterStartValue}', 'ON: ${a.counterOn}', 'OFF: ${a.counterOff}'],
      ControlActionType.hoursCounter => ['Etkinleştir: I${a.hoursEnableInputIndex}', reset, 'Hedef: ${_hours(a.hoursTargetMs)}'],
      ControlActionType.thresholdTrigger => ['Giriş: I${a.thresholdInputIndex}', 'G_T: ${_seconds(a.thresholdGateMs)}', 'ON: ${a.thresholdOn}', 'OFF: ${a.thresholdOff}'],
      _ => [],
    };
  }

}