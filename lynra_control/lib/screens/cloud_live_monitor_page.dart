import 'dart:async';
import 'package:flutter/material.dart';
import 'package:firebase_database/firebase_database.dart';

import '../services/cloud_device_service.dart';

import 'dart:convert';
import 'package:cloud_firestore/cloud_firestore.dart';
import '../models/control_program.dart';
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
    extends State<CloudLiveMonitorPage> {
  late final Stream<DatabaseEvent> _stream;
	late final Stream<DatabaseEvent> _actionStream;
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
_watchDeviceProgram();
    _stream = CloudDeviceService.instance
        .watchLiveData(widget.deviceId);
				_actionStream = CloudDeviceService.instance
    .watchActionData(widget.deviceId);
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
        if (mounted) setState(() {});
      },
    );
  }

  @override
void dispose() {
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
  return StreamBuilder<DatabaseEvent>(
    stream: _actionStream,
    builder: (context, snapshot) {
      if (snapshot.hasError) {
        return const Text('Fonksiyon verileri okunamadı.');
      }

      if (!online) {
        return const Text('Cihaz çevrimdışı.');
      }

      final raw = snapshot.data?.snapshot.value;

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
                      'Q${programAction.outputIndex} • '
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
    },
  );
}
  Widget _signals(String prefix, int? mask) {
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        for (var i = 0; i < 4; i++)
          Padding(
            padding: const EdgeInsets.symmetric(vertical: 4),
            child: Chip(
              label: Text(
                '$prefix${i + 1}  '
                '${mask == null ? "—" : (mask & (1 << i)) != 0 ? "ON" : "OFF"}',
              ),
              backgroundColor:
                  mask != null && (mask & (1 << i)) != 0
                      ? (prefix == 'I'
                              ? Colors.green
                              : Colors.blue)
                          .withValues(alpha: .25)
                      : null,
            ),
          ),
      ],
    );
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
      body: StreamBuilder<DatabaseEvent>(
        stream: _stream,
        builder: (context, snapshot) {
          if (snapshot.hasError) {
            return Center(
              child: Text(
                'Veri okunamadı: ${snapshot.error}',
              ),
            );
          }

          if (!snapshot.hasData) {
            return const Center(
              child: CircularProgressIndicator(),
            );
          }

          final raw = snapshot.data!.snapshot.value;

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
              ListTile(
                contentPadding: EdgeInsets.zero,
                title: const Text('Giriş modu'),
                trailing: Text(
                  manual == null
                      ? '—'
                      : manual
                          ? 'Manuel'
                          : 'Fiziksel',
                ),
              ),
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
                        _signals('I', online ? inputs : null),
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
                        _signals('Q', online ? outputs : null),
                      ],
                    ),
                  ),
                ],
              ),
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
                  Text('Salt okunur uzaktan izleme'),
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