import 'dart:async';
import 'package:flutter/material.dart';
import 'package:firebase_database/firebase_database.dart';

import '../services/cloud_device_service.dart';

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
  Timer? _timer;
StreamSubscription<int>? _offsetSubscription;
int? _serverTimeOffset;
  @override
  void initState() {
    super.initState();

    _stream = CloudDeviceService.instance
        .watchLiveData(widget.deviceId);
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
  super.dispose();
}

  String _stateText(int? state) => switch (state) {
    0 => 'STOP',
    1 => 'PROGRAMMING',
    2 => 'RUN',
    _ => '—',
  };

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
}