import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import '../core/theme/app_preferences.dart';
import '../services/lynra_ble_service.dart';

class ModbusSettingsPage extends StatefulWidget {
  const ModbusSettingsPage({super.key});
  @override
  State<ModbusSettingsPage> createState() => _ModbusSettingsPageState();
}

class _ModbusSettingsPageState extends State<ModbusSettingsPage> {
  final _ble = LynraBleService.instance;
  final _id = TextEditingController();
  final _form = GlobalKey<FormState>();
  Object? _connection;
  int _baud = 9600, _parity = 0, _stop = 1;
  bool _busy = false;
  String? _message;
  String _t(String tr, String en) => AppPreferences.instance.isTurkish ? tr : en;
  bool get _ready => _connection != null && _ble.isConnected && identical(_connection, _ble.connectedRx);

  @override
  void initState() {
    super.initState();
    _ble.addListener(_changed);
    WidgetsBinding.instance.addPostFrameCallback((_) { if (mounted) _load(); });
  }
  void _changed() {
    if (mounted && _connection != null && !_ready) setState(() => _connection = null);
  }
  @override
  void dispose() {
    _ble.removeListener(_changed);
    _id.dispose();
    super.dispose();
  }
  Future<void> _load() async {
    if (_busy || !_ble.isConnected || _ble.commandBusy) return;
    final connection = _ble.connectedRx;
    if (connection == null) return;
    setState(() { _busy = true; _connection = null; _message = null; });
    try {
      final s = await _ble.readModbusSettings();
      if (!mounted || !_ble.isConnected || !identical(connection, _ble.connectedRx)) return;
      setState(() { _id.text = '${s[0]}'; _baud = s[1]; _parity = s[2]; _stop = s[3]; _connection = connection; });
    } catch (e) {
      debugPrint('Modbus settings read: $e');
      if (mounted) setState(() => _message = _t('Ayarlar okunamadı.', 'Could not read settings.'));
    } finally { if (mounted) setState(() => _busy = false); }
  }
  Future<void> _save() async {
    if (!_ready || _busy || _ble.commandBusy || !(_form.currentState?.validate() ?? false)) return;
    final settings = [int.parse(_id.text), _baud, _parity, _stop];
    setState(() { _busy = true; _message = null; });
    try {
      await _ble.saveModbusSettings(settings);
      if (mounted && _ready) setState(() => _message = _t('Kaydedildi ve doğrulandı.', 'Saved and verified.'));
    } catch (e) {
      debugPrint('Modbus settings save: $e');
      if (mounted) setState(() { _connection = null; _message = _t('Kayıt doğrulanamadı. Ayarları tekrar okuyun.', 'Save not verified. Read settings again.'); });
    } finally { if (mounted) setState(() => _busy = false); }
  }
  Widget _choice(String label, int value, Map<int, String> choices, ValueChanged<int> change) =>
    InputDecorator(decoration: InputDecoration(labelText: label, border: const OutlineInputBorder()),
      child: DropdownButtonHideUnderline(child: DropdownButton<int>(
        value: value, isExpanded: true, isDense: true,
        items: choices.entries.map((e) => DropdownMenuItem<int>(value: e.key, child: Text(e.value))).toList(),
        onChanged: (v) { if (v != null) setState(() { change(v); _message = null; }); },
      )));
  @override
  Widget build(BuildContext context) => Scaffold(
    appBar: AppBar(title: Text(_t('Modbus Ayarları', 'Modbus Settings'))),
    body: ListenableBuilder(listenable: _ble, builder: (context, _) {
      if (!_ble.isConnected) return Center(child: Text(_t('Bluetooth bağlantısı kesildi.', 'Bluetooth disconnected.')));
      if (_busy || _ble.commandBusy || _ble.connecting) return const Center(child: CircularProgressIndicator());
      if (!_ready) return Center(child: Column(mainAxisSize: MainAxisSize.min, children: [
        Text(_message ?? _t('Ayarlar okunmalı.', 'Read settings first.')),
        FilledButton(onPressed: _load, child: Text(_t('Tekrar Oku', 'Read again'))),
      ]));
      return Center(child: ConstrainedBox(constraints: const BoxConstraints(maxWidth: 500), child: Form(key: _form, child: ListView(padding: const EdgeInsets.all(16), children: [
        TextFormField(controller: _id, keyboardType: TextInputType.number,
          inputFormatters: [FilteringTextInputFormatter.digitsOnly],
          decoration: const InputDecoration(labelText: 'Slave ID (1–247)', border: OutlineInputBorder()),
          validator: (v) { final n = int.tryParse(v ?? ''); return n == null || n < 1 || n > 247 ? _t('1–247 arasında olmalı.', 'Must be between 1 and 247.') : null; }),
        const SizedBox(height: 16),
        _choice('Baud rate', _baud, {for (final b in LynraBleService.modbusBaudRates) b: '$b'}, (v) => _baud = v),
        const SizedBox(height: 16),
        _choice('Parity', _parity, {0: _t('Yok (None)', 'None'), 1: _t('Çift (Even)', 'Even'), 2: _t('Tek (Odd)', 'Odd')}, (v) => _parity = v),
        const SizedBox(height: 16),
        _choice('Stop bit', _stop, const {1: '1', 2: '2'}, (v) => _stop = v),
        const SizedBox(height: 16),
        Text(_t('Kaydetme sonrası Master ayarlarını da güncelleyin. Veri biti: 8.', 'Update master settings after saving. Data bits: 8.')),
        const SizedBox(height: 16),
        FilledButton(onPressed: _save, child: Text(_t('Kaydet', 'Save'))),
        OutlinedButton(onPressed: _load, child: Text(_t('Tekrar Oku', 'Read again'))),
        if (_message != null) Text(_message!, textAlign: TextAlign.center),
      ]))));
    }),
  );
}
