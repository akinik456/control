import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:firebase_auth/firebase_auth.dart';
import '../services/lynra_ble_service.dart';
import '../services/cloud_device_service.dart';
import '../core/theme/app_preferences.dart';

class FirmwareUpdatePage extends StatefulWidget {
  final String deviceId;
  final Map<String, dynamic> device;
  final Map<String, dynamic> firmware;

  const FirmwareUpdatePage({super.key, required this.deviceId,
    required this.device, required this.firmware});

  @override
  State<FirmwareUpdatePage> createState() => _FirmwareUpdatePageState();
}

class _FirmwareUpdatePageState extends State<FirmwareUpdatePage> {
  bool _busy = false;
  String _status = '';
  double? _progress;
  bool _cancel = false;
  bool _cancellable = false;
  bool _verified = false;
  bool _needsVerification = false;
  final _ble = LynraBleService.instance;

  Future<void> _saveVerifiedVersion(String uid) async {
    final tr = AppPreferences.instance.isTurkish;
    _needsVerification = true;
    final peripheral = _ble.connectedDevice;
    final version = _ble.firmwareVersion;
    final model = _ble.deviceModel, target = _ble.deviceTarget, hw = _ble.hardwareVersion;
    if (peripheral == null || version == null || model == null || target == null || hw == null ||
        _ble.firmwareVersionCode != widget.firmware['versionCode'] ||
        model != widget.firmware['model'] || target != widget.firmware['target'] || hw != widget.firmware['hardwareVersion']) throw StateError('Firmware identity mismatch');
    if (mounted) setState(() => _status = tr ? 'BLE doğrulandı. Firestore kaydı güncelleniyor...' : 'BLE verified. Saving version...');
    try {
      final id = await _ble.readDeviceId();
      final pairing = await _ble.readPairingCode();
      if (id != widget.deviceId || !_ble.isConnected || _ble.connectedDevice != peripheral ||
          _ble.firmwareVersion != version || FirebaseAuth.instance.currentUser?.uid != uid) throw StateError('Device or account changed');
      await CloudDeviceService.instance.updateDeviceFirmwareVersion(expectedUid: uid,
        deviceId: id, pairingCode: pairing, firmwareVersion: version,
        model: model, target: target, hardwareVersion: hw);
      if (mounted) setState(() { _verified = true; _needsVerification = false;
        _status = tr ? 'Güncelleme başarılı. BLE ve Firestore: $version' : 'Update successful. BLE and Firestore: $version'; });
    } catch (e) {
      throw StateError(tr ? 'BLE versiyonu doğrulandı ($version), ancak kayıt güncellenemedi. Tekrar doğrulayın: $e' : 'BLE verified ($version), but saving failed. Verify again: $e');
    }
  }

  Future<void> _updateFirmware() async {
    if (_busy || _verified) return;
    final tr = AppPreferences.instance.isTurkish;
    String t(String a, String b) => tr ? a : b;
    final uid = FirebaseAuth.instance.currentUser?.uid;
    final peripheral = _ble.connectedDevice;
    if (uid == null || peripheral == null || !_ble.isConnected || _ble.commandBusy || _ble.connecting) {
      setState(() => _status = t('Önce ilgili cihaza BLE ile bağlanın.', 'Connect to the device via BLE first.'));
      return;
    }
    setState(() { _busy = true; _cancel = false; _progress = null; });
    try {
      final id = await _ble.readDeviceId();
      if (id != widget.deviceId) throw StateError(t('Yanlış cihaz bağlı.', 'Wrong device connected.'));
      final expected = widget.firmware['versionCode'];
      if (_ble.firmwareVersionCode == expected && _ble.deviceModel == widget.firmware['model'] &&
          _ble.deviceTarget == widget.firmware['target'] && _ble.hardwareVersion == widget.firmware['hardwareVersion']) {
        await _saveVerifiedVersion(uid);
        return;
      }
      if (_needsVerification) throw StateError(t('Yeni versiyon doğrulanamadı. Cihazı kontrol edin.', 'New version not verified. Check the device.'));
      if (!mounted) return;
      final confirmed = await showDialog<bool>(context: context, builder: (ctx) => AlertDialog(
        title: Text(t('Firmware güncellensin mi?', 'Update firmware?')),
        content: Text(t('Aktarım sırasında cihaz STOP durumuna geçer. Makineyi güvenli duruma alın ve cihazın enerjisini kesmeyin.', 'The device enters STOP during transfer. Make the machine safe and keep device power on.')),
        actions: [TextButton(onPressed: () => Navigator.pop(ctx, false), child: Text(t('İptal', 'Cancel'))),
          FilledButton(onPressed: () => Navigator.pop(ctx, true), child: Text(t('Güncelle', 'Update')))]));
      if (confirmed != true || !mounted) return;
      setState(() { _status = t('Firmware indiriliyor ve doğrulanıyor...', 'Downloading and verifying firmware...'); _cancellable = true; });
      final result = await CloudDeviceService.instance.downloadFirmware(widget.device, widget.firmware);
      if (!mounted || _cancel || FirebaseAuth.instance.currentUser?.uid != uid) throw StateError(t('İşlem iptal edildi.', 'Operation cancelled.'));
      setState(() => _status = t('BLE aktarımı başlıyor...', 'Starting BLE transfer...'));
      try {
        await _ble.transferFirmware(expectedDeviceId: widget.deviceId, image: result.image, manifest: result.manifest,
          isCancelled: () => !mounted || _cancel || FirebaseAuth.instance.currentUser?.uid != uid,
          onProgress: (sent, total) {
            if (!mounted) return;
            final percent = sent * 100 ~/ total;
            if (sent == total || _progress == null || percent != (_progress! * 100).round()) {
              setState(() { _progress = percent / 100; _cancellable = sent < total;
                _status = sent == total ? t('İmaj doğrulanıyor, cihaz yeniden başlatılıyor...', 'Verifying image and rebooting...') : '$percent%'; });
            }
          });
      } catch (e) {
        if (!e.toString().contains('OTA final result requires reconnect')) rethrow;
        debugPrint('OTA final result uncertain: $e');
      }
      _needsVerification = true;
      if (!mounted) return;
      setState(() { _cancellable = false; _progress = null; _status = t('Yeni versiyon doğrulanıyor...', 'Verifying new version...'); });
      // Wait for the reboot; do not resend firmware if the final reply was lost.
      for (var i = 0; i < 20 && _ble.isConnected; i++) {
        await Future<void>.delayed(const Duration(milliseconds: 250));
      }
      if (_ble.isConnected) await _ble.disconnect();
      for (var i = 0; i < 3; i++) {
        if (!mounted || FirebaseAuth.instance.currentUser?.uid != uid) return;
        await Future<void>.delayed(const Duration(seconds: 2));
        if (!_ble.isConnected) await _ble.connect(peripheral);
        if (_ble.isConnected && !_ble.connecting && !_ble.commandBusy) break;
      }
      if (!_ble.isConnected || await _ble.readDeviceId() != widget.deviceId ||
          _ble.firmwareVersionCode != expected || _ble.deviceModel != widget.firmware['model'] ||
          _ble.deviceTarget != widget.firmware['target'] || _ble.hardwareVersion != widget.firmware['hardwareVersion']) {
        throw StateError(t('Yeni versiyon doğrulanamadı. Tekrar BLE ile bağlanıp doğrulayın.', 'New version not verified. Reconnect via BLE and verify again.'));
      }
      await _saveVerifiedVersion(uid);
    } catch (e) {
      if (mounted) setState(() => _status = '${t('Hata', 'Error')}: $e');
    } finally {
      if (mounted) setState(() { _busy = false; _cancellable = false; _progress = null; });
    }
  }
  Future<void> _createUpdateLink() async {
    if (_busy || _verified || _needsVerification) return;
    final tr = AppPreferences.instance.isTurkish;
    String t(String a, String b) => tr ? a : b;
    setState(() { _busy = true; _status = t('Link oluşturuluyor...', 'Creating link...'); });
    try {
      final result = await CloudDeviceService.instance.createFirmwareUpdateLink(
        deviceId: widget.deviceId, firmwareVersion: widget.firmware['version'] as String);
      if (!mounted) return;
      setState(() => _status = t('Güncelleme linki oluşturuldu.', 'Update link created.'));
      await showDialog<void>(context: context, builder: (ctx) => AlertDialog(
        title: Text(t('Güncelleme linki', 'Update link')),
        content: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.start, children: [
          Text(t('24 saat geçerli. Yalnızca güvendiğiniz kişiyle paylaşın.', 'Valid for 24 hours. Share only with someone you trust.')),
          const SizedBox(height: 12),
          SelectableText(result.url),
          const SizedBox(height: 8),
          Text('${t('Son geçerlilik', 'Expires')}: ${result.expiresAt.toLocal().toString().substring(0, 16)}'),
        ]),
        actions: [
          TextButton(onPressed: () => Navigator.pop(ctx), child: Text(t('Kapat', 'Close'))),
          FilledButton.icon(onPressed: () async {
            await Clipboard.setData(ClipboardData(text: result.url));
            if (!mounted || !ctx.mounted) return;
            Navigator.pop(ctx);
            setState(() => _status = t('Link kopyalandı. İstediğiniz uygulamada paylaşabilirsiniz.', 'Link copied. Share it in any app.'));
          }, icon: const Icon(Icons.copy), label: Text(t('Kopyala', 'Copy'))),
        ],
      ));
    } catch (e) {
      if (mounted) setState(() => _status = '${t('Hata', 'Error')}: $e');
    } finally {
      if (mounted) setState(() => _busy = false);
    }
  }

  @override
  Widget build(BuildContext context) {
    final device = widget.device, deviceId = widget.deviceId, firmware = widget.firmware;
    final tr = AppPreferences.instance.isTurkish;
    String t(String a, String b) => tr ? a : b;
    Widget detail(String label, Object? value) => Padding(
      padding: const EdgeInsets.symmetric(vertical: 4),
      child: Row(children: [Expanded(child: Text(label)),
        Flexible(child: Text(value?.toString() ?? t('Bilinmiyor', 'Unknown'),
          textAlign: TextAlign.end, style: const TextStyle(fontWeight: FontWeight.w600)))]),
    );
    return PopScope(canPop: !_busy, child: Scaffold(
      appBar: AppBar(title: Text(t('Firmware Güncelleme', 'Firmware Update'))),
      body: ListView(padding: const EdgeInsets.all(16), children: [
        Card(child: Padding(padding: const EdgeInsets.all(16), child: Column(
          crossAxisAlignment: CrossAxisAlignment.start, children: [
            Text((device['name'] ?? deviceId).toString(),
              style: Theme.of(context).textTheme.titleLarge),
            const SizedBox(height: 4),
            SelectableText(deviceId),
            const Divider(),
            detail(t('Model', 'Model'), device['model']),
            detail(t('İşlemci', 'Processor'), device['target']),
            detail(t('Donanım', 'Hardware'), device['hardwareVersion']),
            const Divider(),
            detail(t('Kayıtlı versiyon', 'Registered version'), _verified ? firmware['version'] : device['firmwareVersion']),
            detail(t('Yeni versiyon', 'New version'), firmware['version']),
          ],
        ))),
        const SizedBox(height: 20),
        FilledButton.icon(onPressed: _busy || _verified ? null : _updateFirmware, icon: const Icon(Icons.bluetooth),
          label: Text(_needsVerification ? t('Versiyonu doğrula', 'Verify version') : t('BLE üzerinden güncelle', 'Update via BLE'))),
        if (_busy) LinearProgressIndicator(value: _progress),
        if (_status.isNotEmpty) SelectableText(_status),
        if (_cancellable) TextButton(onPressed: _cancel ? null : () => setState(() { _cancel = true; _cancellable = false; }), child: Text(t('İptal', 'Cancel'))),
        const SizedBox(height: 12),
        OutlinedButton.icon(onPressed: _busy || _verified || _needsVerification ? null : _createUpdateLink, icon: const Icon(Icons.link),
          label: Text(t('Güncelleme linki oluştur', 'Create update link'))),
      ]),
    ));
  }
}
