import 'package:flutter/material.dart';
import '../core/theme/app_preferences.dart';
import '../services/lynra_ble_service.dart';

class IoSettingsPage extends StatefulWidget {
  const IoSettingsPage({super.key});

  @override
  State<IoSettingsPage> createState() => _IoSettingsPageState();
}

class _IoSettingsPageState extends State<IoSettingsPage> {
  int _modbusInputs = 0, _modbusOutputs = 0;
  int _cloudInputs = 0, _cloudOutputs = 0;
  bool get _tr => AppPreferences.instance.isTurkish;
  String _t(String tr, String en) => _tr ? tr : en;

  final _ble = LynraBleService.instance;
  Object? _loadedConnection;
  bool _busy = false;
  String? _message;
  bool get _ready => _loadedConnection != null &&
      identical(_loadedConnection, _ble.connectedRx) && _ble.isConnected;

  @override
  void initState() {
    super.initState();
    _ble.addListener(_connectionChanged);
    WidgetsBinding.instance.addPostFrameCallback((_) {
      if (mounted) _load();
    });
  }

  void _connectionChanged() {
    if (!_ready && _loadedConnection != null && mounted) {
      setState(() => _loadedConnection = null);
    }
  }

  @override
  void dispose() {
    _ble.removeListener(_connectionChanged);
    super.dispose();
  }

  Future<void> _load() async {
    if (_busy || !_ble.isConnected || _ble.commandBusy) return;
    final connection = _ble.connectedRx;
    final counts = _modelCounts[_ble.deviceModel];
    if (connection == null || counts == null) return;
    setState(() { _busy = true; _loadedConnection = null; _message = null; });
    try {
      final m = await _ble.readIoSettings();
      if (!mounted || !_ble.isConnected || !identical(connection, _ble.connectedRx)) return;
      final im = (1 << counts.$1) - 1;
      final om = (1 << counts.$2) - 1;
      if ((m[0] & ~im) != 0 || (m[2] & ~im) != 0 ||
          (m[1] & ~om) != 0 || (m[3] & ~om) != 0 ||
          (m[0] & m[2]) != 0 || (m[1] & m[3]) != 0) {
        throw const FormatException('Invalid I/O masks');
      }
      setState(() {
        _modbusInputs = m[0]; _modbusOutputs = m[1];
        _cloudInputs = m[2]; _cloudOutputs = m[3];
        _loadedConnection = connection;
      });
    } catch (e) {
      if (mounted) setState(() => _message = _t('Ayarlar okunamadı.', 'Could not read settings.'));
      debugPrint('I/O settings read: $e');
    } finally {
      if (mounted) setState(() => _busy = false);
    }
  }

  Future<void> _save() async {
    if (!_ready || _busy || _ble.commandBusy) return;
    setState(() { _busy = true; _message = null; });
    try {
      await _ble.saveIoSettings([_modbusInputs, _modbusOutputs, _cloudInputs, _cloudOutputs]);
      if (mounted && _ready) setState(() => _message = _t('Ayarlar kaydedildi ve doğrulandı.', 'Settings saved and verified.'));
    } catch (e) {
      if (mounted) setState(() {
        _loadedConnection = null;
        _message = _t('Kayıt doğrulanamadı. Ayarları tekrar okuyun.', 'Save not verified. Read settings again.');
      });
      debugPrint('I/O settings save: $e');
    } finally {
      if (mounted) setState(() => _busy = false);
    }
  }

  Widget _section(bool input, int count) {
    final modbus = input ? _modbusInputs : _modbusOutputs;
    final cloud = input ? _cloudInputs : _cloudOutputs;
    return Card(
      child: Padding(
        padding: const EdgeInsets.all(12),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            Text(input ? _t('Dijital Girişler', 'Digital Inputs') : _t('Dijital Çıkışlar', 'Digital Outputs'),
              style: Theme.of(context).textTheme.titleMedium),
            const SizedBox(height: 12),
            Row(children: [
              const SizedBox(width: 44),
              Expanded(child: Text(_t('Modbus kontrolü', 'Modbus control'), textAlign: TextAlign.center)),
              Expanded(child: Text(_t('Cloud yazma izni', 'Cloud write access'), textAlign: TextAlign.center)),
            ]),
            const Divider(),
            for (int i = 0; i < count; i++)
              Row(children: [
                SizedBox(width: 44, child: Text('${input ? 'I' : 'Q'}${i + 1}')),
                Expanded(child: Center(child: Checkbox(
                  value: (modbus & (1 << i)) != 0,
                  onChanged: (value) => setState(() {
                    _message = null;
                    final bit = 1 << i;
                    if (input) {
                      _modbusInputs = value == true ? _modbusInputs | bit : _modbusInputs & ~bit;
                      if (value == true) _cloudInputs &= ~bit;
                    } else {
                      _modbusOutputs = value == true ? _modbusOutputs | bit : _modbusOutputs & ~bit;
                      if (value == true) _cloudOutputs &= ~bit;
                    }
                  }),
                ))),
                Expanded(child: Center(child: Checkbox(
                  value: (cloud & (1 << i)) != 0,
                  onChanged: (modbus & (1 << i)) != 0 ? null : (value) => setState(() {
                    _message = null;
                    final bit = 1 << i;
                    if (input) {
                      _cloudInputs = value == true ? _cloudInputs | bit : _cloudInputs & ~bit;
                    } else {
                      _cloudOutputs = value == true ? _cloudOutputs | bit : _cloudOutputs & ~bit;
                    }
                  }),
                ))),
              ]),
          ],
        ),
      ),
    );
  }

  // Only confirmed hardware models are listed. Unknown models fail closed.
  static const _modelCounts = <String, (int, int)>{
    'LC-44': (4, 4),
  };

  @override
  Widget build(BuildContext context) {
    final ble = LynraBleService.instance;
    return Scaffold(
      appBar: AppBar(title: Text(_t('I/O Giriş-Çıkış Ayarları', 'I/O Settings'))),
      body: ListenableBuilder(
        listenable: ble,
        builder: (context, _) {
          if (!ble.isConnected) {
            return Center(child: Text(_t('Bluetooth bağlantısı kesildi.', 'Bluetooth disconnected.')));
          }
          if (_busy || ble.connecting || ble.commandBusy) {
            return const Center(child: CircularProgressIndicator());
          }
          final counts = _modelCounts[ble.deviceModel];
          if (counts == null) {
            return Center(child: Padding(
              padding: const EdgeInsets.all(16),
              child: Text(_t('Cihazın I/O bilgisi belirlenemedi. Yeniden bağlanın.', 'Device I/O information unavailable. Reconnect.'), textAlign: TextAlign.center),
            ));
          }
          if (!_ready) {
            return Center(child: Column(mainAxisSize: MainAxisSize.min, children: [
              Text(_message ?? _t('Ayarlar okunmalı.', 'Read settings first.')),
              FilledButton(onPressed: _load, child: Text(_t('Tekrar Oku', 'Read again'))),
            ]));
          }
          return ListView(
              padding: const EdgeInsets.all(16),
              children: [
                Text('${ble.deviceModel} — ${counts.$1} DI / ${counts.$2} DO', textAlign: TextAlign.center),
                const SizedBox(height: 12),
                _section(true, counts.$1),
                const SizedBox(height: 12),
                _section(false, counts.$2),
                const SizedBox(height: 12),
                Text(_t('Modbus kontrolündeki kanallar Cloud üzerinden değiştirilemez.', 'Modbus-controlled channels cannot be changed via Cloud.')),
                const SizedBox(height: 16),
                FilledButton(onPressed: _save, child: Text(_t('Kaydet', 'Save'))),
                if (_message != null) Text(_message!, textAlign: TextAlign.center),
              ],
            );
        },
      ),
    );
  }
}
