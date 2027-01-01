import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:firebase_auth/firebase_auth.dart';
import '../core/theme/app_preferences.dart';
import '../services/cloud_device_service.dart';

import '../models/control_program.dart';
import '../services/lynra_ble_service.dart';

class BleConnectionPage extends StatefulWidget {
  final ControlProgram? program;

  final bool connectionOnly;
	final bool returnOnConnect;
	
const BleConnectionPage({
  super.key,
  this.program,
  this.connectionOnly = false,
	this.returnOnConnect = false,
});

  @override
  State<BleConnectionPage> createState() => _BleConnectionPageState();
}

class _BleConnectionPageState extends State<BleConnectionPage> {
  final LynraBleService _ble = LynraBleService();

  bool _pairing = false;

  String tr(String turkish, String english) =>
      AppPreferences.instance.isTurkish ? turkish : english;

  Future<void> _pairCurrentDevice() async {
    final uid = FirebaseAuth.instance.currentUser?.uid;
    if (_pairing || !_ble.isConnected || _ble.commandBusy ||
        _ble.connecting || _ble.pendingAck != null) return;
    if (uid == null) {
      _message(tr('Önce hesabınıza giriş yapın.', 'Please sign in to your account first.'));
      return;
    }
    final device = _ble.connectedDevice;
    bool valid() => mounted && _ble.isConnected &&
        _ble.connectedDevice == device && FirebaseAuth.instance.currentUser?.uid == uid;
    setState(() => _pairing = true);
    try {
      final deviceId = await _ble.readDeviceId();
      if (!valid()) return;
      final code = await _ble.readPairingCode();
      if (!valid()) return;
      final version = _ble.firmwareVersion;
      if (version == null || version.isEmpty) {
        _message(tr('Firmware versiyonu okunamadı. Yeniden bağlanın.',
            'Firmware version unavailable. Reconnect to the device.'));
        return;
      }
      final pairedId = await CloudDeviceService.instance.pairDevice(
        code, deviceId: deviceId, firmwareVersion: version,
        
      );
      if (!mounted || FirebaseAuth.instance.currentUser?.uid != uid) return;
      if (pairedId != deviceId) throw StateError('DEVICE_ID_MISMATCH');
      _message(tr('Cihaz hesabınıza eklendi.', 'Device added to your account.'));
    } catch (e) {
      if (mounted && FirebaseAuth.instance.currentUser?.uid == uid) {
        _message(tr('İşlem doğrulanamadı. Cihazlarım listesini kontrol edin.',
            'Unable to confirm. Check your device list.'));
      }
    } finally {
      if (mounted) setState(() => _pairing = false);
    }
  }

  void _message(String message) {
    if (!mounted) return;
    ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text(message)));
  }

  @override
  void initState() {
    super.initState();
    _ble.addListener(_refresh);
  }
	Future<void> _readPairingCode() async {
  try {
    final code = await _ble.readPairingCode();

    if (!mounted) return;

    await showDialog<void>(
      context: context,
      builder: (context) => AlertDialog(
        title: const Text('Pairing Code'),
        content: SelectableText(code),
        actions: [
          TextButton.icon(
            onPressed: () async {
              await Clipboard.setData(ClipboardData(text: code));
              if (!mounted) return;
              ScaffoldMessenger.of(this.context).showSnackBar(
                const SnackBar(content: Text('Kopyalandı')),
              );
            },
            icon: const Icon(Icons.copy_outlined),
            label: const Text('Kopyala'),
          ),
          TextButton(
            onPressed: () => Navigator.pop(context),
            child: const Text('Tamam'),
          ),
        ],
      ),
    );
  } catch (e) {
    if (!mounted) return;

    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(content: Text('Okuma hatası: $e')),
    );
  }
}
  void _refresh() {
    if (mounted) setState(() {});
  }

  @override
  void dispose() {
    _ble.removeListener(_refresh);
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final busy = _pairing || _ble.connecting || _ble.commandBusy || _ble.pendingAck != null;
    final canCommand = _ble.isConnected && !busy;
    return Scaffold(
      appBar: AppBar(title: const Text('LynraControl BLE')),
      body: Column(
        children: [
          Padding(
            padding: const EdgeInsets.fromLTRB(16, 12, 16, 4),
            child: Text('BLE: ${_ble.status}'),
          ),
          Padding(
            padding: const EdgeInsets.only(bottom: 4),
            child: Text('PLC: ${_ble.plcStatus}',
              style: const TextStyle(fontWeight: FontWeight.bold)),
          ),
          if (_ble.isConnected)
            Padding(
              padding: const EdgeInsets.only(bottom: 4),
              child: Text(
                'Model: ${_ble.deviceModel ?? tr('Bilinmiyor', 'Unknown')}  •  Firmware: ${_ble.firmwareVersion ?? tr('Bilinmiyor', 'Unknown')}',
                textAlign: TextAlign.center,
              ),
            ),
          Padding(
            padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 8),
            child: FilledButton.icon(
              onPressed: _ble.scanning || busy || _ble.isConnected ? null : _ble.scan,
              icon: const Icon(Icons.bluetooth_searching),
              label: Text(_ble.scanning ? 'Aranıyor...' : 'Cihaz Ara'),
            ),
          ),
          Expanded(
            child: ListView.builder(
              itemCount: _ble.devices.length,
              itemBuilder: (context, index) {
                final device = _ble.devices[index].device;
                return RadioListTile<String>(
                  title: const Text('LynraControl'),
                  subtitle: Text(device.remoteId.toString()),
                  value: device.remoteId.toString(),
                  groupValue: _ble.selectedDevice?.remoteId.toString(),
                  onChanged: _ble.isConnected || busy
                      ? null
                      : (_) => _ble.selectDevice(device),
                );
              },
            ),
          ),
          Padding(
            padding: const EdgeInsets.fromLTRB(16, 4, 16, 8),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                FilledButton(
                  onPressed: busy || (!_ble.isConnected && _ble.selectedDevice == null)
                      ? null
                      : () async {
    await _ble.connectOrDisconnect();

    if (!mounted) return;

    if (widget.returnOnConnect && _ble.isConnected) {
      Navigator.pop(context);
    }
  },
                  child: Text(_ble.connecting
                      ? 'Please wait...'
                      : _ble.isConnected ? 'Disconnect' : 'Connect'),
                ),
								const SizedBox(height: 8),
								OutlinedButton(
									onPressed: canCommand ? _readPairingCode : null,
									child: const Text('Pairing Code Oku'),
								),
                const SizedBox(height: 8),
                FilledButton.icon(
                  onPressed: canCommand ? _pairCurrentDevice : null,
                  icon: _pairing
                      ? const SizedBox(width: 18, height: 18,
                          child: CircularProgressIndicator(strokeWidth: 2))
                      : const Icon(Icons.cloud_outlined),
                  label: Text(_pairing
                      ? tr('Ekleniyor...', 'Adding...')
                      : tr('Hesabıma Ekle', 'Add to My Account')),
                ),
								if (!widget.connectionOnly) ...[
                const SizedBox(height: 8),
                FilledButton(
                  onPressed: canCommand && widget.program != null
                      ? () async {
                          try {
                            widget.program!.validateForTransfer();
                          } on FormatException catch (e) {
                            _message('Program hatalı: ${e.message}');
                            return;
                          }
                          final stopAfter = await showDialog<bool>(
                            context: context,
                            builder: (ctx) => SimpleDialog(
                              title: Text(tr('Program nasıl yüklensin?', 'How to upload?')),
                              children: [
                                SimpleDialogOption(
                                  onPressed: () => Navigator.pop(ctx, true),
                                  child: Text(tr('Test için yükle (STOP)', 'Upload for testing (STOP)')),
                                ),
                                if (widget.program?.requiresAnalogFormat != true) SimpleDialogOption(
                                  onPressed: () => Navigator.pop(ctx, false),
                                  child: Text(tr('Yükle ve çalıştır (RUN)', 'Upload and run (RUN)')),
                                ),
                              ],
                            ),
                          );
                          if (stopAfter == null || !mounted || !_ble.isConnected) return;
                          final ok = await _ble.sendProgram(widget.program, stopAfter: stopAfter);
                          if (!mounted) return;
                          _message(ok
                              ? (stopAfter
                                  ? tr('Program doğrulandı. Cihaz STOP durumunda.', 'Program verified. Device is in STOP.')
                                  : tr('Program başarıyla cihaza gönderildi.', 'Program successfully sent to the device.'))
                              : (_ble.programTransferError ??
                                  tr('Program gönderimi doğrulanamadı.', 'Program transfer could not be confirmed.')));
                        }
                      : null,
                  child: const Text('Cihaza Program Gönder'),
                ),
                const SizedBox(height: 8),
                Row(
                  children: [
                    Expanded(
                      child: FilledButton(
                        onPressed: canCommand && widget.program?.hasAnalog != true ? () => _ble.sendPlcCommand(0x20) : null,
                        child: const Text('RUN'),
                      ),
                    ),
                    const SizedBox(width: 12),
                    Expanded(
                      child: OutlinedButton(
                        onPressed: canCommand ? () => _ble.sendPlcCommand(0x21) : null,
                        child: const Text('STOP'),
                      ),
                    ),
										
										
                  ],
                ),
								],
              ],
            ),
          ),
        ],
      ),
    );
  }
}
