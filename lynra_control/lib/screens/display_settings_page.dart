import 'dart:async';
import 'dart:convert';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../core/theme/app_preferences.dart';
import '../models/display_settings.dart';
import '../models/display_sources.dart';
import 'display_custom_page.dart';
import '../services/lynra_ble_service.dart';

class DisplaySettingsPage extends StatefulWidget {
  const DisplaySettingsPage({super.key});

  @override
  State<DisplaySettingsPage> createState() => _DisplaySettingsPageState();
}

class _DisplaySettingsPageState extends State<DisplaySettingsPage> {
  final _ble = LynraBleService.instance;
  final _form = GlobalKey<FormState>();
  final _standard = TextEditingController();
  final _custom = TextEditingController();
  DisplaySettings? _snapshot;
  DisplaySettings? _customDraft;
  String? _programSnapshot;
  Object? _connection;
  bool _busy = false;
  bool _error = false;
  String? _message;
  int _mode = 0, _rotation = 0;

  String _t(String tr, String en) => AppPreferences.instance.isTurkish ? tr : en;
  bool get _ready => _snapshot != null && _ble.supportsDisplaySettings &&
      _connection != null && identical(_connection, _ble.connectedRx);

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addPostFrameCallback((_) {
      if (mounted) _load();
    });
  }

  @override
  void dispose() {
    _standard.dispose();
    _custom.dispose();
    super.dispose();
  }

  void _apply(DisplaySettings settings, Object? connection) {
    _snapshot = settings;
    _customDraft = null;
    _programSnapshot = null;
    _connection = connection;
    _mode = settings.mode;
    _rotation = settings.rotation;
    _standard.text = settings.standardSeconds.toString();
    _custom.text = settings.customSeconds.toString();
  }

  Future<void> _load() async {
    if (_busy || _ble.commandBusy || !_ble.supportsDisplaySettings) return;
    final connection = _ble.connectedRx;
    setState(() {
      _busy = true;
      _snapshot = null;
      _customDraft = null;
      _programSnapshot = null;
      _connection = null;
      _message = null;
      _error = false;
    });
    try {
      final settings = await _ble.readDisplaySettings();
      if (!mounted || !identical(connection, _ble.connectedRx)) return;
      setState(() => _apply(settings, connection));
    } catch (e) {
      debugPrint('TFT settings read: $e');
      if (mounted) setState(() {
        _error = true;
        _message = e is TimeoutException
            ? _t('Ekran ayarları yanıt vermedi. Firmware sürümünü kontrol edin.',
                'No display settings response. Check the firmware version.')
            : _t('Ekran ayarları okunamadı.', 'Could not read display settings.');
      });
    } finally {
      if (mounted) setState(() => _busy = false);
    }
  }

  Future<void> _save() async {
    if (!_ready || _busy || _ble.commandBusy ||
        !(_form.currentState?.validate() ?? false)) return;
    final original = _snapshot!;
    final connection = _connection;
    final stdSeconds = _mode == 2 ? int.tryParse(_standard.text) : original.standardSeconds;
    final customSeconds = _mode == 2 ? int.tryParse(_custom.text) : original.customSeconds;
    if (stdSeconds == null || stdSeconds < 1 || stdSeconds > 3600 ||
        customSeconds == null || customSeconds < 1 || customSeconds > 3600) {
      setState(() {
        _error = true;
        _message = _t('Süreler 1–3600 saniye arasında olmalı.',
            'Durations must be between 1 and 3600 seconds.');
      });
      return;
    }
    final desired = (_customDraft ?? original).withGeneral(
      mode: _mode,
      rotation: _rotation,
      standardSeconds: stdSeconds,
      customSeconds: customSeconds,
    );
    FocusScope.of(context).unfocus();
    setState(() {
      _busy = true;
      _message = null;
      _error = false;
    });
    try {
      if (_customDraft != null) {
        final program = await _ble.readProgram();
        if (!mounted || !identical(connection, _ble.connectedRx)) return;
        if (jsonEncode(program.toJson()) != _programSnapshot) {
          setState(() {
            _customDraft = null;
            _programSnapshot = null;
            _error = true;
            _message = _t('Cihaz programı değişti. CUSTOM kaynaklarını tekrar seçin.',
                'Device program changed. Select CUSTOM sources again.');
          });
          return;
        }
      }
      final actual = await _ble.saveDisplaySettings(original, desired);
      if (!mounted || !identical(connection, _ble.connectedRx)) return;
      setState(() {
        _apply(actual, connection);
        _message = _t('Kaydedildi ve doğrulandı.', 'Saved and verified.');
      });
      debugPrint('TFT WRITE + READBACK PASS');
    } catch (e) {
      debugPrint('TFT settings save: $e');
      if (mounted) setState(() {
        _snapshot = null;
        _customDraft = null;
        _programSnapshot = null;
        _connection = null;
        _error = true;
        _message = e.toString().contains('CONFLICT')
            ? _t('Cihazdaki ayarlar değişmiş. Tekrar okuyun.',
                'Device settings changed. Read again.')
            : _t('Kayıt doğrulanamadı. Ayarları tekrar okuyun.',
                'Save not verified. Read settings again.');
      });
    } finally {
      if (mounted) setState(() => _busy = false);
    }
  }

  Future<void> _editCustom() async {
    if (!_ready || _busy || _ble.commandBusy) return;
    final connection = _connection;
    final base = _customDraft ?? _snapshot!;
    setState(() { _busy = true; _changed(); });
    try {
      final program = await _ble.readProgram();
      if (!mounted || !identical(connection, _ble.connectedRx)) return;
      final sources = DisplaySources.fromProgram(program);
      final signature = jsonEncode(program.toJson());
      if (sources.isEmpty) {
        setState(() {
          _error = true;
          _message = _t('Cihaz programında gösterilebilecek fonksiyon verisi yok.',
              'No displayable function values in the device program.');
        });
        return;
      }
      if (_programSnapshot != null && signature != _programSnapshot) {
        setState(() { _customDraft = null; _programSnapshot = null; });
      }
      final result = await Navigator.of(context).push<DisplaySettings>(
        MaterialPageRoute(builder: (_) => DisplayCustomPage(
          settings: _customDraft ?? _snapshot ?? base,
          sources: sources, programName: program.name,
        )),
      );
      if (mounted && identical(connection, _ble.connectedRx) && result != null) {
        setState(() {
          _customDraft = result;
          _programSnapshot = signature;
          _message = _t('CUSTOM değişiklikleri hazır. Cihaza göndermek için Kaydet.',
              'CUSTOM changes ready. Save to send to the device.');
        });
      }
    } catch (e) {
      debugPrint('TFT program read for custom fields: $e');
      if (mounted) setState(() {
        _error = true;
        _message = _t('Cihaz programı okunamadı. Önce cihazda geçerli bir program olmalı.',
            'Could not read device program. A valid program must be loaded.');
      });
    } finally {
      if (mounted) setState(() => _busy = false);
    }
  }

  void _changed() {
    _message = null;
    _error = false;
  }

  Widget _choice(String label, int value, Map<int, String> choices,
      ValueChanged<int> change) => InputDecorator(
    decoration: InputDecoration(labelText: label,
        border: const OutlineInputBorder()),
    child: DropdownButtonHideUnderline(child: DropdownButton<int>(
      value: value,
      isExpanded: true,
      isDense: true,
      items: [
        for (final e in choices.entries)
          DropdownMenuItem(value: e.key, child: Text(e.value)),
      ],
      onChanged: (v) {
        if (v != null) setState(() { change(v); _changed(); });
      },
    )),
  );

  Widget _duration(String label, TextEditingController controller) =>
      TextFormField(
        controller: controller,
        keyboardType: TextInputType.number,
        inputFormatters: [
          FilteringTextInputFormatter.digitsOnly,
          LengthLimitingTextInputFormatter(4),
        ],
        decoration: InputDecoration(labelText: label,
            suffixText: _t('sn', 's'), border: const OutlineInputBorder()),
        validator: (value) {
          final n = int.tryParse(value ?? '');
          return n == null || n < 1 || n > 3600
              ? _t('1–3600 arasında olmalı.', 'Must be between 1 and 3600.')
              : null;
        },
        onChanged: (_) => setState(_changed),
      );

  Widget _messageText() => Text(_message ?? '',
      textAlign: TextAlign.center,
      style: TextStyle(color: _error ? Theme.of(context).colorScheme.error : null));

  @override
  Widget build(BuildContext context) => Scaffold(
    appBar: AppBar(title: Text(_t('Ekran Ayarları', 'Display Settings'))),
    body: ListenableBuilder(listenable: _ble, builder: (context, _) {
      if (!_ble.isConnected) {
        return Center(child: Text(_t('Bluetooth bağlantısı kesildi.', 'Bluetooth disconnected.')));
      }
      if (_busy || _ble.commandBusy || _ble.connecting) {
        return const Center(child: CircularProgressIndicator());
      }
      if (!_ble.supportsDisplaySettings) {
        return Center(child: Text(_t('Bu cihaz ekran ayarlarını desteklemiyor.',
            'This device does not support display settings.')));
      }
      if (!_ready) {
        return Center(child: Padding(padding: const EdgeInsets.all(16),
          child: Column(mainAxisSize: MainAxisSize.min, children: [
            if (_message != null) _messageText(),
            FilledButton(onPressed: _load, child: Text(_t('Tekrar Oku', 'Read again'))),
          ])));
      }
      final s = _customDraft ?? _snapshot!;
      return Center(child: ConstrainedBox(
        constraints: const BoxConstraints(maxWidth: 500),
        child: Form(key: _form, child: ListView(
          padding: const EdgeInsets.all(16),
          children: [
            _choice(_t('Ekran modu', 'Screen mode'), _mode, {
              0: 'STANDARD',
              1: 'CUSTOM',
              2: 'MIX',
            }, (v) => _mode = v),
            const SizedBox(height: 16),
            _choice(_t('Ekran yönü', 'Screen rotation'), _rotation,
                const {0: '0°', 1: '90°', 2: '180°', 3: '270°'},
                (v) => _rotation = v),
            if (_mode == 2) ...[
              const SizedBox(height: 16),
              _duration(_t('STANDARD süresi', 'STANDARD duration'), _standard),
              const SizedBox(height: 16),
              _duration(_t('CUSTOM süresi', 'CUSTOM duration'), _custom),
            ],
            const SizedBox(height: 16),
            Card(child: Column(children: [
              ListTile(
                  title: Text(_t('CUSTOM alanları', 'CUSTOM fields')),
                  subtitle: Text(_t('${s.layout} alan', '${s.layout} fields')),
                  trailing: const Icon(Icons.chevron_right),
                  onTap: _editCustom),
              for (var i = 0; i < s.layout; i++) ...[
                const Divider(height: 1),
                ListTile(
                  title: Text(s.fieldTitle(i).isEmpty ? '${i+1}' : s.fieldTitle(i)),
                  subtitle: Text('R${s.fieldRule(i)} / A${s.fieldAction(i)}'),
                  trailing: Text(s.fieldUnit(i)),
                  onTap: _editCustom,
                ),
              ],
            ])),
            const SizedBox(height: 16),
            FilledButton.icon(onPressed: _save, icon: const Icon(Icons.save),
                label: Text(_t('Kaydet', 'Save'))),
            OutlinedButton(onPressed: _load, child: Text(_t('Tekrar Oku', 'Read again'))),
            if (_message != null) _messageText(),
          ],
        )),
      ));
    }),
  );
}
