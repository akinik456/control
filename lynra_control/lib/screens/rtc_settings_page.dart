import 'dart:async';
import 'dart:io';

import 'package:flutter/material.dart';
import 'package:geolocator/geolocator.dart';

import '../core/theme/app_preferences.dart';
import '../models/rtc_settings.dart';
import '../services/lynra_ble_service.dart';

class RtcSettingsPage extends StatefulWidget {
  const RtcSettingsPage({super.key});

  @override
  State<RtcSettingsPage> createState() => _RtcSettingsPageState();
}

enum _LocationFailure { disabled, denied, unavailable }

class _RtcSettingsPageState extends State<RtcSettingsPage> {
  final _ble = LynraBleService.instance;
  RtcSnapshot? _snapshot;
  Object? _connection;
  bool _busy = false, _error = false;
  String? _message, _progress;

  String _t(String tr, String en) =>
      AppPreferences.instance.isTurkish ? tr : en;

  bool get _ready => _ble.supportsRtcSettings && _snapshot != null &&
      _connection != null && identical(_connection, _ble.connectedRx);
  bool get _idle => !_busy && !_ble.commandBusy && !_ble.connecting;
  bool get _canWrite => _ble.plcStatus == 'STOP' && _ble.manualMode == false;
  bool get _editable => _idle && _ready && _canWrite;

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addPostFrameCallback((_) {
      if (mounted) _load();
    });
  }

  String _two(int n) => n.toString().padLeft(2, '0');
  String _time(int s) =>
      '${_two(s ~/ 3600)}:${_two(s ~/ 60 % 60)}:${_two(s % 60)}';

  String _errorText(Object error) {
    if (error == _LocationFailure.disabled) {
      return _t('Konum hizmetini açıp tekrar deneyin.',
          'Turn on location services and try again.');
    }
    if (error == _LocationFailure.denied) {
      return _t('Konum izni gerekli. Ayarlardan izin verip tekrar deneyin.',
          'Location permission is required. Allow it in settings and try again.');
    }
    if (error == _LocationFailure.unavailable) {
      return _t('Konum alınamadı. Konum hizmetini kontrol edip tekrar deneyin.',
          'Could not get your location. Check location services and try again.');
    }
    if (error is RtcProtocolException && error.status == 2) {
      return _t('Güncelleme için cihaz STOP modunda ve manuel kontrol kapalı olmalı.',
          'Updating requires STOP mode and manual control off.');
    }
    if (error.toString().contains('CONFLICT')) {
      return _t('Cihaz ayarları değişmiş. Yenileyip tekrar deneyin.',
          'Device settings changed. Refresh and try again.');
    }
    return _t('İşlem doğrulanamadı. Yenile ile cihazı kontrol edip tekrar deneyin.',
        'Update could not be verified. Refresh the device and try again.');
  }

  Future<void> _load() async {
    if (!_idle || !_ble.supportsRtcSettings) return;
    final connection = _ble.connectedRx;
    setState(() {
      _busy = true;
      _message = null;
      _error = false;
      _progress = _t('Cihaz okunuyor…', 'Reading device…');
    });
    try {
      await _ble.requestIo();
      if (!mounted || !identical(connection, _ble.connectedRx)) return;
      final value = await _ble.readRtcSettings();
      if (!mounted || !identical(connection, _ble.connectedRx)) return;
      setState(() {
        _snapshot = value;
        _connection = connection;
      });
    } catch (e) {
      if (mounted && identical(connection, _ble.connectedRx)) {
        setState(() {
          _snapshot = null;
          _connection = null;
          _error = true;
          _message = _errorText(e);
        });
      }
    } finally {
      if (mounted) setState(() { _busy = false; _progress = null; });
    }
  }

  Future<Position> _getLocation() async {
    try {
      if (!await Geolocator.isLocationServiceEnabled()) {
        throw _LocationFailure.disabled;
      }
      var permission = await Geolocator.checkPermission();
      if (permission == LocationPermission.denied) {
        permission = await Geolocator.requestPermission();
      }
      if (permission != LocationPermission.whileInUse &&
          permission != LocationPermission.always) {
        throw _LocationFailure.denied;
      }
      // Read once, on demand only. No background permission or tracking.
      final position = await Geolocator.getCurrentPosition(
        locationSettings: const LocationSettings(
          accuracy: LocationAccuracy.high,
          timeLimit: Duration(seconds: 30),
        ),
      ).timeout(const Duration(seconds: 35));
      if (!position.latitude.isFinite || !position.longitude.isFinite ||
          position.latitude.abs() > 90 || position.longitude.abs() > 180) {
        throw _LocationFailure.unavailable;
      }
      return position;
    } on _LocationFailure {
      rethrow;
    } catch (e) {
      debugPrint('RTC location acquisition failed: ${e.runtimeType}');
      throw _LocationFailure.unavailable;
    }
  }

  Future<void> _sync() async {
    if (!_editable) return;
    final connection = _connection;
    final original = _snapshot!.config;
    var writeAttempted = false;
    setState(() {
      _busy = true;
      _message = null;
      _error = false;
      _progress = _t('Konum alınıyor…', 'Getting location…');
    });

    bool sameLink() => mounted && _ble.isConnected &&
        identical(connection, _ble.connectedRx);

    try {
      final position = await _getLocation();
      if (!sameLink()) return;
      // The location permission dialog may have been open for a while.
      // Refresh PLC state before the BLE service takes its exclusive gate.
      await _ble.requestIo();
      if (!sameLink()) return;
      if (!_canWrite || _ble.commandBusy || _ble.connecting) {
        throw const RtcProtocolException(2);
      }
      setState(() {
        _progress = _t('Cihaz güncelleniyor…', 'Updating device…');
      });
      writeAttempted = true;
      final result = await _ble.syncRtcFromHost(
        original: original,
        latitude: position.latitude,
        longitude: position.longitude,
        connection: connection,
      );
      if (!sameLink()) return;
      setState(() {
        _snapshot = result;
        _connection = connection;
        _message = _t('Saat ve konum güncellendi.', 'Clock and location updated.');
      });
    } catch (e) {
      debugPrint('RTC synchronization failed: ${e.runtimeType}');
      if (sameLink()) {
        setState(() {
          // A two-command write may have been interrupted after the first.
          // Do not show the old values as current.
          if (writeAttempted) {
            _snapshot = null;
            _connection = null;
          }
          _error = true;
          _message = _errorText(e);
        });
      }
    } finally {
      if (mounted) setState(() { _busy = false; _progress = null; });
    }
  }

  Widget _row(String name, String value, {Color? color}) => Padding(
    padding: const EdgeInsets.symmetric(vertical: 5),
    child: Row(children: [
      Expanded(child: Text(name)),
      Text(value, style: TextStyle(fontWeight: FontWeight.w600, color: color)),
    ]),
  );

  Widget _card(List<Widget> children) => Card(
    child: Padding(padding: const EdgeInsets.all(14),
      child: Column(crossAxisAlignment: CrossAxisAlignment.stretch,
          children: children)),
  );

  @override
  Widget build(BuildContext context) => Scaffold(
    appBar: AppBar(title: Text(_t('Saat ve Konum', 'Clock and Location'))),
    body: ListenableBuilder(listenable: _ble, builder: (context, _) {
      if (!_ble.isConnected) {
        return Center(child: Text(_t('Bluetooth bağlantısı kesildi.',
            'Bluetooth disconnected.')));
      }
      final s = _ready ? _snapshot : null;
      final colors = Theme.of(context).colorScheme;
      return Center(child: ConstrainedBox(
        constraints: const BoxConstraints(maxWidth: 500),
        child: ListView(padding: const EdgeInsets.all(16), children: [
          Row(children: [
            Expanded(child: Text(
              _ble.manualMode == true ? 'MANUEL / MANUAL' : _ble.plcStatus,
              style: TextStyle(color: _editable ? colors.primary : null,
                  fontWeight: FontWeight.bold))),
            OutlinedButton.icon(onPressed: _idle ? _load : null,
              icon: const Icon(Icons.refresh),
              label: Text(_t('Yenile', 'Refresh'))),
          ]),
          if (_busy) ...[
            const LinearProgressIndicator(),
            if (_progress != null)
              Padding(padding: const EdgeInsets.symmetric(vertical: 8),
                child: Text(_progress!)),
          ],
          if (_message != null)
            Padding(padding: const EdgeInsets.symmetric(vertical: 10),
              child: Text(_message!, style: TextStyle(
                  color: _error ? colors.error : colors.primary))),
          if (s != null) ...[
            _card([
              Text(_t('Cihaz Saati (son okuma)', 'Device Clock (last read)'),
                  style: Theme.of(context).textTheme.titleMedium),
              const SizedBox(height: 8),
              Center(child: Text(s.clockValid ? _time(s.localSeconds) : '--:--:--',
                  style: Theme.of(context).textTheme.headlineMedium)),
              Center(child: Text(s.clockValid
                  ? '${_two(s.day)}.${_two(s.month)}.${s.year}'
                  : _t('Saat ayarlanmalı', 'Clock needs updating'))),
              const SizedBox(height: 8),
              _row(_t('Konum', 'Location'), s.config.locationValid
                  ? _t('Ayarlı', 'Set') : _t('Ayarlanmadı', 'Not set')),
              const SizedBox(height: 12),
              FilledButton.icon(
                onPressed: _editable ? _sync : null,
                icon: const Icon(Icons.sync),
                label: Text(Platform.isWindows
                    ? _t('Bilgisayardan güncelle', 'Update from computer')
                    : _t('Telefondan güncelle', 'Update from phone'))),
              if (!_canWrite && !_busy)
                Padding(padding: const EdgeInsets.only(top: 8),
                  child: Text(_t('Güncellemek için cihaz STOP modunda olmalı.',
                      'The device must be in STOP mode to update.'))),
            ]),
            const SizedBox(height: 8),
            _card([
              Text(_t('Bugünün Güneş Saatleri', "Today's Solar Times"),
                  style: Theme.of(context).textTheme.titleMedium),
              _row(_t('Gün doğumu', 'Sunrise'), s.solarValid
                  ? _time(s.sunriseSeconds) : '—', color: colors.primary),
              _row(_t('Gün batımı', 'Sunset'), s.solarValid
                  ? _time(s.sunsetSeconds) : '—', color: colors.primary),
              if (!s.solarValid) Text(!s.config.locationValid || !s.clockValid
                  ? _t('Saat ve konumu güncelleyin.', 'Update clock and location.')
                  : _t('Bugün için güneş saatleri kullanılamıyor.',
                      'Solar times unavailable for today.')),
            ]),
          ],
        ]),
      ));
    }),
  );
}
