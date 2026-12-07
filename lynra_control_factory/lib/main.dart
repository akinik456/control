import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'package:flutter/material.dart';
import 'package:firebase_core/firebase_core.dart';
import 'package:firebase_auth/firebase_auth.dart';
import 'firebase_options.dart';
import 'firmware_publish_page.dart';
import 'package:pointycastle/export.dart'
    show ECPrivateKey, ECPublicKey;
import 'services/license_service.dart';
import 'services/production_service.dart';
import 'services/factory_ble_service.dart';

Future<void> main() async {
  WidgetsFlutterBinding.ensureInitialized();
  await Firebase.initializeApp(options: DefaultFirebaseOptions.currentPlatform);
  runApp(const FactoryApp());
}

class FactoryApp extends StatelessWidget {
  const FactoryApp({super.key});

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      debugShowCheckedModeBanner: false,
      title: 'LynraControl Factory',
      theme: ThemeData(
        colorSchemeSeed: Colors.blue,
        useMaterial3: true,
        visualDensity: VisualDensity.compact,
        materialTapTargetSize: MaterialTapTargetSize.shrinkWrap,
      ),
      home: const FactoryLoginPage(),
    );
  }
}

class FactoryLoginPage extends StatefulWidget {
  const FactoryLoginPage({super.key});

  @override
  State<FactoryLoginPage> createState() => _FactoryLoginPageState();
}

class _FactoryLoginPageState extends State<FactoryLoginPage> {
  final _email = TextEditingController();
  final _password = TextEditingController();
  bool _busy = false;
  bool _authorized = false;
  String _message = '';

  @override
  void dispose() {
    _email.dispose();
    _password.dispose();
    super.dispose();
  }

  Future<void> _login() async {
    if (_busy) return;
    setState(() { _busy = true; _message = ''; });
    final auth = FirebaseAuth.instance;
    try {
      final result = await auth.signInWithEmailAndPassword(
        email: _email.text.trim(), password: _password.text,
      );
      debugPrint('FACTORY AUTH: sign-in OK; project=${Firebase.app().options.projectId}; uid=${result.user!.uid}');
      final token = await result.user!.getIdTokenResult(true);
      final rawToken = token.token;
      if (rawToken == null || rawToken.isEmpty) {
        throw StateError('Firebase ID token alınamadı.');
      }
      final parts = rawToken.split('.');
      if (parts.length != 3) {
        throw StateError('Geçersiz ID token biçimi.');
      }
      final payload = jsonDecode(utf8.decode(
        base64Url.decode(base64Url.normalize(parts[1])),
      )) as Map<String, dynamic>;
      // Windows SDK may omit custom claims from IdTokenResult.claims.
      // This is a UI gate only; backend must verify the signed ID token.
      final claim = payload['factoryAdmin'];
      if (claim is! bool || !claim) {
        throw StateError('Factory yetkisi yok.');
      }
      debugPrint('FACTORY AUTH: authorized');
      if (!mounted) return;
      _password.clear();
      setState(() => _authorized = true);
    } catch (e) {
      final message = e is FirebaseAuthException ? '${e.code}: ${e.message}' : e.toString();
      debugPrint('FACTORY AUTH ERROR: $message');
      try { await auth.signOut(); } catch (_) {}
      if (mounted) setState(() => _message = message);
    } finally {
      if (mounted) setState(() => _busy = false);
    }
  }

  Future<void> _logout() async {
    setState(() { _authorized = false; _busy = true; });
    try {
      await FirebaseAuth.instance.signOut();
    } catch (_) {
      if (mounted) setState(() => _message = 'Oturum kapatma hatası.');
    } finally {
      if (mounted) setState(() => _busy = false);
    }
  }

  @override
  Widget build(BuildContext context) {
    if (_authorized) {
      return StreamBuilder<User?>(
        stream: FirebaseAuth.instance.authStateChanges(),
        builder: (context, snapshot) {
          if (snapshot.connectionState == ConnectionState.waiting) {
            return const Scaffold(body: Center(child: CircularProgressIndicator()));
          }
          if (snapshot.data == null) {
            return Scaffold(body: Center(child: FilledButton(
              onPressed: _logout, child: const Text('Giriş ekranına dön'),
            )));
          }
          return FactoryPage(onLogout: _logout);
        },
      );
    }
    return Scaffold(
      appBar: AppBar(title: const Text('LynraControl Factory')),
      body: Center(child: SingleChildScrollView(
        padding: const EdgeInsets.all(24),
        child: SizedBox(width: 360, child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            const Text('Factory yönetici girişi', style: TextStyle(fontSize: 20)),
            const SizedBox(height: 16),
            TextField(controller: _email, enabled: !_busy,
              keyboardType: TextInputType.emailAddress,
              decoration: const InputDecoration(labelText: 'E-posta', border: OutlineInputBorder())),
            const SizedBox(height: 12),
            TextField(controller: _password, enabled: !_busy, obscureText: true,
              onSubmitted: (_) => _login(),
              decoration: const InputDecoration(labelText: 'Parola', border: OutlineInputBorder())),
            const SizedBox(height: 12),
            FilledButton(onPressed: _busy ? null : _login,
              child: Text(_busy ? 'Bekleyiniz...' : 'Giriş yap')),
            if (_message.isNotEmpty) Text(_message),
          ],
        )),
      )),
    );
  }
}

class FactoryPage extends StatefulWidget {
  const FactoryPage({super.key, required this.onLogout});
  final Future<void> Function() onLogout;

  @override
  State<FactoryPage> createState() => _FactoryPageState();
}

class _FactoryPageState extends State<FactoryPage> {
final _ble = FactoryBleService();
  ECPrivateKey? _privateKey;
  ECPublicKey? _publicKey;

  String _status = 'Anahtar oluşturulmadı.';

  void _generateKeys() {
  try {
    if (File(LicenseService.privateKeyPath).existsSync() ||
        File(LicenseService.publicKeyPath).existsSync()) {
      throw StateError('Mevcut anahtar dosyaları var.');
    }

    final pair = LicenseService.generateKeyPair();

    final privateKey = pair.privateKey as ECPrivateKey;
    final publicKey = pair.publicKey as ECPublicKey;

    LicenseService.saveKeyPair(privateKey, publicKey);

    setState(() {
      _privateKey = privateKey;
      _publicKey = publicKey;
      _status = 'Anahtar çifti oluşturuldu ve kaydedildi.';
    });
  } catch (e) {
    setState(() {
      _status = 'Hata: $e';
    });
  }
}
@override
void initState() {
  super.initState();
  _loadKeys();
  _ble.addListener(_connectionChanged);
  _wifiTimer = Timer.periodic(const Duration(seconds: 2), (_) {
    if (!_polling) _wifiPollFuture = _pollWifi();
  });
}

void _loadKeys() {
  try {
    if (LicenseService.keysExist()) {
      final pair = LicenseService.loadKeyPair();

      _privateKey = pair.privateKey;
      _publicKey = pair.publicKey;

      _status = 'Mevcut anahtar çifti yüklendi.';
    } else if (
        File(LicenseService.privateKeyPath).existsSync() ||
        File(LicenseService.publicKeyPath).existsSync()) {
      _status = 'HATA: Anahtar dosyalarından biri eksik.';
    }
  } catch (e) {
    _status = 'Anahtar yükleme hatası: $e';
  }
}	
	
final _deviceIdController = TextEditingController();
final _ssidController = TextEditingController();
final _passwordController = TextEditingController();

bool _savingWifiConfig = false;
String _activationCode = '';

@override
void dispose() {
  _wifiTimer?.cancel();
  _ble.removeListener(_connectionChanged);
  _ble.dispose();
  _deviceIdController.dispose();
_ssidController.dispose();
_passwordController.dispose();  
super.dispose();
}
void _generateActivationCode() {
  if (_privateKey == null || _publicKey == null) {
    return;
  }

  try {
    final deviceId = _deviceIdController.text;

    final code = LicenseService.generateActivationCode(
      deviceId,
      _privateKey!,
    );

    final valid = LicenseService.verifyActivationCode(
      deviceId,
      code,
      _publicKey!,
    );

    if (!valid) {
      throw StateError('İmza doğrulama başarısız.');
    }

    setState(() {
      _activationCode = code;
      _status = 'Aktivasyon kodu üretildi ve doğrulandı.';
    });
  } catch (e) {
    setState(() {
      _activationCode = '';
      _status = 'Hata: $e';
    });
  }
}
  Timer? _wifiTimer;
  int? _wifiState;
  bool? _productionActive;
  ProductionProfile? _productionProfile;
  Future<void> _editProductionProfile() async {
    final old = _productionProfile;
    final values = [old?.model ?? 'LC-4DI-4DO', old?.pcbId ?? 'PROTO',
      old?.pcbRevision ?? '1.0', old?.hardwareProfile.toString() ?? '1',
      ...(old?.capabilities ?? [4,4,0,0,1,1,1,1,0]).map((v) => v.toString())];
    final labels = ['Model','PCB ID','PCB revizyonu','Hardware Profile ID',
      'DI','DO','AI','AO','RS232','RS485','BLE (0/1)','Wi-Fi (0/1)','RTC (0/1)'];
    final result = await showDialog<ProductionProfile>(context: context, builder: (ctx) {
      String? error;
      return StatefulBuilder(builder: (ctx, refresh) => AlertDialog(
        title: const Text('Üretim profili'),
        content: SizedBox(width: 420, child: SingleChildScrollView(child: Column(
          mainAxisSize: MainAxisSize.min, children: [
            for (var i=0; i<labels.length; i++) TextFormField(
              initialValue: values[i], decoration: InputDecoration(labelText: labels[i]),
              onChanged: (v) => values[i] = v.trim()),
            if (error != null) Text(error!, style: const TextStyle(color: Colors.red)),
          ]))),
        actions: [TextButton(onPressed: () => Navigator.pop(ctx), child: const Text('İptal')),
          FilledButton(onPressed: () {
            try {
              final profile = ProductionProfile(values[0], values[1], values[2],
                int.parse(values[3]), values.skip(4).map(int.parse).toList());
              Navigator.pop(ctx, profile);
            } catch (e) { refresh(() => error = e.toString()); }
          }, child: const Text('Seç'))]));
    });
    if (mounted && result != null) setState(() => _productionProfile = result);
  }

  bool _polling = false;
  Future<void>? _wifiPollFuture;
  bool _waitingForPoll = false;

  Future<void> _afterWifiPoll(Future<void> Function() action) async {
    if (_waitingForPoll) return;
    _waitingForPoll = true;
    try {
      await _wifiPollFuture;
      if (mounted) await action();
    } finally {
      _waitingForPoll = false;
    }
  }
  bool _reading = false;
  int _connectionGeneration = 0;
  bool _wasConnected = false;

  void _connectionChanged() {
    if (_wasConnected != _ble.isConnected) {
      _wasConnected = _ble.isConnected;
      _connectionGeneration++;
      if (mounted) setState(() { _wifiState = null; _productionActive = null; });
    }
  }

  Future<void> _pollWifi() async {
    if (!mounted || !_ble.isConnected || _ble.connecting ||
        _ble.busy || _polling || _waitingForPoll || _reading || _activating || _savingWifiConfig) return;
    final generation = _connectionGeneration;
    _polling = true;
    int? value;
    try {
      value = await _ble.readWifiState();
    } catch (_) {
      value = null;
    } finally {
      _polling = false;
      if (mounted && generation == _connectionGeneration &&
          _ble.isConnected && _wifiState != value) {
        setState(() => _wifiState = value);
      }
    }
  }

  String get _wifiLabel {
    if (!_ble.isConnected) return 'BLE bağlı değil';
    return switch (_wifiState) {
      0 => 'Wi-Fi lisansı yok',
      1 => 'Wi-Fi yapılandırılmamış',
      2 => 'Bağlanıyor / yeniden bağlanıyor',
      3 => 'Wi-Fi bağlı',
      4 => 'Firebase oturum bilgisi hazır',
      5 => 'Bulut çevrimiçi',
      6 => 'Wi-Fi task hatası',
      _ => 'Durum bekleniyor / okunamadı',
    };
  }

  InputDecoration _field(String label) => InputDecoration(
    labelText: label, isDense: true,
    contentPadding: const EdgeInsets.symmetric(horizontal: 12, vertical: 10),
    border: const OutlineInputBorder(),
  );

  @override
  Widget build(BuildContext context) {
    final ready = _privateKey != null && _publicKey != null;
    return Scaffold(
      appBar: AppBar(title: const Text('LynraControl Factory'), toolbarHeight: 48,
        actions: [TextButton(onPressed: () => Navigator.of(context).push(MaterialPageRoute(builder: (_) => const FirmwarePublishPage())), child: const Text('Firmware Yayınla')), TextButton(onPressed: widget.onLogout, child: const Text('Çıkış'))]),
      body: Align(
        alignment: Alignment.topCenter,
        child: SingleChildScrollView(
          padding: const EdgeInsets.all(12),
          child: SizedBox(
            width: 600,
            child: ListenableBuilder(
              listenable: _ble,
              builder: (context, child) {
                final idle = !_reading && !_activating && !_savingWifiConfig && (!_ble.busy || _polling);
                final canRead = _ble.isConnected && !_ble.connecting && idle;
                return Column(
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: [
                    Wrap(spacing: 8, runSpacing: 4, children: [
                      FilledButton.icon(
                        onPressed: _ble.scanning || _ble.connecting || _ble.isConnected ? null : _ble.scan,
                        icon: const Icon(Icons.bluetooth_searching),
                        label: Text(_ble.scanning ? 'Taranıyor...' : 'Cihazları Tara'),
                      ),
                      FilledButton.icon(
                        onPressed: _ble.connecting || _ble.selectedDevice == null || !idle
                          ? null : () => _afterWifiPoll(_ble.isConnected ? _ble.disconnect : _ble.connect),
                        icon: Icon(_ble.isConnected ? Icons.bluetooth_disabled : Icons.bluetooth_connected),
                        label: Text(_ble.connecting ? 'Bekleyiniz...' : _ble.isConnected ? 'Bağlantıyı Kes' : 'Bağlan'),
                      ),
                    ]),
                    if (_ble.scanning) const LinearProgressIndicator(),
                    ..._ble.devices.map((result) {
                      final device = result.device;
                      return Card(
                        margin: const EdgeInsets.symmetric(vertical: 2),
                        child: ListTile(
                          dense: true,
                          visualDensity: VisualDensity.compact,
                          leading: const Icon(Icons.bluetooth),
                          title: const Text('LynraControl'),
                          subtitle: Text(device.remoteId.toString()),
                          trailing: Text('${result.rssi} dBm'),
                          selected: _ble.selectedDevice?.remoteId == device.remoteId,
                          onTap: _ble.connecting || _ble.isConnected ? null : () => _ble.selectDevice(device),
                        ),
                      );
                    }),
                    Text(_ble.status),
                    Wrap(spacing: 8, runSpacing: 4, children: [
                      FilledButton(onPressed: canRead ? () => _afterWifiPoll(_readDeviceId) : null, child: const Text('Cihaz Kimliğini Oku')),
                      FilledButton(onPressed: canRead ? () => _afterWifiPoll(_readWifiLicense) : null, child: const Text('Wi-Fi Lisans Durumunu Oku')),
                    ]),
                    const Divider(height: 12),
                    const Text('Üretim Aktivasyonu', style: TextStyle(fontSize: 16, fontWeight: FontWeight.bold)),
                    Text(_productionActive == null ? 'Üretim durumu okunmadı' :
                        _productionActive! ? 'Üretim aktivasyonu AKTİF' : 'Üretim aktivasyonu YOK'),
                    Align(alignment: Alignment.centerLeft, child: FilledButton(
                      onPressed: canRead ? () => _afterWifiPoll(_readProductionStatus) : null,
                      child: const Text('Üretim Durumunu Oku'),
                    )),
                    const SizedBox(height: 8),
                    Text(_productionProfile?.model ?? 'Üretim profili seçilmedi'),
                    OutlinedButton(onPressed: _activating ? null : _editProductionProfile, child: const Text('Üretim profili düzenle')),
                    FilledButton(onPressed: canRead ? () => _afterWifiPoll(_produce) : null, child: const Text('Üretim Aktivasyonu / Tamamla')),
                    const Text('Aktivasyon sonrası yeniden bağlanıp aynı butona basın.'),
                    const Divider(height: 12),
                    Align(alignment: Alignment.centerLeft, child: FilledButton(
                      onPressed: ready || _activating ? null : _generateKeys,
                      child: const Text('Anahtar Çifti Oluştur'),
                    )),
                    const SizedBox(height: 4),
                    TextField(
                      controller: _deviceIdController, maxLength: 12,
                      enabled: !_activating,
                      onChanged: (_) => setState(() => _activationCode = ''),
                      decoration: _field('Cihaz Kimliği').copyWith(hintText: '12 karakter HEX', counterText: ''),
                    ),
                    const SizedBox(height: 4),
                    Wrap(spacing: 8, runSpacing: 4, children: [
                      FilledButton(onPressed: ready && !_activating ? _generateActivationCode : null,
                        child: const Text('Aktivasyon Kodu Üret')),
                      FilledButton(onPressed: canRead && _activationCode.isNotEmpty ? () => _afterWifiPoll(_activateWifiLicense) : null,
                        child: Text(_activating ? 'Aktivasyon yapılıyor...' : 'Wi-Fi Lisansını Aktive Et')),
                    ]),
                    if (_activationCode.isNotEmpty) SelectableText(_activationCode),
                    const Divider(height: 12),
                    const Text('Wi-Fi Yapılandırma', style: TextStyle(fontSize: 16, fontWeight: FontWeight.bold)),
                    const SizedBox(height: 4),
                    TextField(controller: _ssidController, decoration: _field('Wi-Fi SSID')),
                    const SizedBox(height: 6),
                    TextField(controller: _passwordController, obscureText: true, decoration: _field('Wi-Fi Şifresi')),
                    const SizedBox(height: 4),
                    Align(alignment: Alignment.centerLeft, child: FilledButton(
                      onPressed: canRead ? () => _afterWifiPoll(_saveWifiConfig) : null,
                      child: Text(_savingWifiConfig ? 'Kaydediliyor...' : 'Wi-Fi Bilgilerini Kaydet'),
                    )),
                    Row(children: [
                      Icon(_wifiState == 5 ? Icons.cloud_done : Icons.cloud_off,
                        color: _wifiState == 5 ? Colors.green : null, size: 20),
                      const SizedBox(width: 8),
                      Expanded(child: Text(_wifiLabel)),
                    ]),
                    const Divider(height: 12),
                    Text(_status),
                  ],
                );
              },
            ),
          ),
        ),
      ),
    );
  }

Future<void> _readDeviceId() async {
  if (_reading || _polling || _ble.busy) return;
  setState(() => _reading = true);
  try {
    final id = await _ble.readDeviceId();

    if (!mounted) return;

    setState(() {
      _deviceIdController.text = id;
      _activationCode = '';
      _status = 'Cihaz kimliği okundu.';
    });
  } catch (e) {
    if (!mounted) return;

    setState(() {
      _status = 'Cihaz kimliği okuma hatası: $e';
    });
  } finally {
    if (mounted) setState(() => _reading = false);
  }
}	
Future<void> _produce() async {
  if (_reading || _polling || _activating || _savingWifiConfig || _ble.busy || !_ble.isConnected) return;
  final generation = _connectionGeneration;
  setState(() { _activating = true; _status = 'Üretim kaydı kontrol ediliyor...'; });
  void checkConnection() {
    if (!mounted || !_ble.isConnected || generation != _connectionGeneration) throw StateError('BLE bağlantısı değişti.');
  }
  String stage = 'Cihaz kimliği';
  void trace(String value) {
    stage = value;
    debugPrint('PRODUCTION: $stage');
    if (mounted) setState(() => _status = stage);
  }
  try {
    trace('Cihaz kimliği okunuyor');
    final id = await _ble.readDeviceId();
    trace('Üretim durumu okunuyor');
    final active = await _ble.readProductionStatus();
    final selected = _productionProfile;
    if (!active && selected == null) throw StateError('Üretim profili seçilmedi.');
    trace('Firebase prepareProduction');
    final data = await ProductionService.call('prepareProduction', {
      'deviceId': id,
      if (!active) 'profile': jsonEncode(selected!.toJson()),
    });
    checkConnection();
    if (active) {
      trace('Pairing kodu okunuyor');
      final code = await _ble.readPairingCode();
      checkConnection();
      trace('Firebase completeProduction');
      final result = await ProductionService.call('completeProduction', {'deviceId': id, 'pairingCode': code});
      if (result['status'] != 'ACTIVE') throw StateError('Üretim kaydı tamamlanmadı.');
      if (mounted) setState(() { _productionActive = true; _status = 'Üretim aktivasyonu ve Firestore kaydı ACTIVE.'; });
    } else {
      if (data['status'] != 'PENDING') throw StateError('Sunucu kaydı ile cihaz durumu uyuşmuyor.');
      trace('Sunucu profili doğrulanıyor');
      final profile = ProductionProfile.fromJson(Map<String, dynamic>.from(data['profile'] as Map));
      trace('Üretim kaydı imzalanıyor');
      final record = ProductionService.sign(id, data['uniqueCode'] as String, profile, productionTime: data['productionTime'] as int);
      trace('BLE üretim kaydı aktarılıyor');
      if (!await _ble.activateProduction(record)) throw StateError('Üretim imzası veya kayıt reddedildi.');
      checkConnection();
      trace('ESP yeniden başlatılıyor');
      await _ble.restartDevice();
      if (mounted) setState(() => _status = 'NVS kayıt OK. Yeniden bağlanıp Üretim Aktivasyonu / Tamamla butonuna basın.');
    }
  } catch (e) {
    final detail = e is StateError ? e.message : e.runtimeType.toString();
    debugPrint('PRODUCTION ERROR [$stage]: $detail');
    if (mounted) setState(() => _status = 'Üretim hatası [$stage]: $detail');
  } finally {
    if (mounted) setState(() => _activating = false);
  }
}

Future<void> _readProductionStatus() async {
  if (_reading || _polling || _ble.busy || !_ble.isConnected) return;
  final generation = _connectionGeneration;
  setState(() { _reading = true; _productionActive = null; });
  try {
    final active = await _ble.readProductionStatus();
    if (mounted && generation == _connectionGeneration && _ble.isConnected) {
      setState(() => _productionActive = active);
    }
  } catch (_) {
    if (mounted && generation == _connectionGeneration) {
      setState(() => _status = 'Üretim durumu okunamadı.');
    }
  } finally {
    if (mounted) setState(() => _reading = false);
  }
}

Future<void> _readWifiLicense() async {
  if (_reading || _polling || _ble.busy) return;
  setState(() => _reading = true);
  try {
    final enabled = await _ble.readWifiLicense();

    if (!mounted) return;

    setState(() {
      _status = enabled
          ? 'Wi-Fi lisansı AKTİF'
          : 'Wi-Fi lisansı YOK';
    });
  } catch (e) {
    if (!mounted) return;

    setState(() {
      _status = 'Lisans okuma hatası: $e';
    });
  } finally {
    if (mounted) setState(() => _reading = false);
  }
}
bool _activating = false;

Future<void> _activateWifiLicense() async {
  if (_activating || _activationCode.isEmpty) return;

  setState(() {
    _activating = true;
  });

  try {
    final id = await _ble.readDeviceId();

    if (id != _deviceIdController.text.trim().toUpperCase()) {
      throw StateError('Bağlı cihazın kimliği farklı.');
    }

    final result = await _ble.activateWifiLicense(
      _activationCode,
    );

    if (!mounted) return;

    setState(() {
      _status = result
          ? 'Aktivasyon başarılı - NVS kayıt OK'
          : 'Aktivasyon reddedildi.';
    });

  } catch (e) {
    if (!mounted) return;

    setState(() {
      _status = 'Aktivasyon hatası: $e';
    });
  } finally {
    if (mounted) {
      setState(() {
        _activating = false;
      });
    }
  }
}
Future<void> _saveWifiConfig() async {
  if (_savingWifiConfig) return;

  setState(() {
    _savingWifiConfig = true;
  });

  try {
    final result = await _ble.saveWifiConfig(
      _ssidController.text,
      _passwordController.text,
    );

    if (!mounted) return;

    setState(() {
      _status = result
          ? 'Wi-Fi bilgileri kaydedildi.'
          : 'Wi-Fi yapılandırması reddedildi.';
    });
  } catch (e) {
    if (!mounted) return;

    setState(() {
      _status = 'Wi-Fi kayıt hatası: $e';
    });
  } finally {
    if (mounted) {
      setState(() {
        _savingWifiConfig = false;
      });
    }
  }
}
}