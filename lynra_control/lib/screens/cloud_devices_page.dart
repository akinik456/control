import 'package:flutter/material.dart';
import 'package:firebase_auth/firebase_auth.dart';
import 'package:cloud_firestore/cloud_firestore.dart';
import 'dart:async';
import '../services/cloud_device_service.dart';
import '../core/theme/app_preferences.dart';
import 'cloud_live_monitor_page.dart';
import 'firmware_update_page.dart';
import 'package:firebase_database/firebase_database.dart';
import '../models/control_program.dart';
class CloudDevicesPage extends StatefulWidget {
  const CloudDevicesPage({super.key, this.programPicker = false});
  final bool programPicker;

  @override
  State<CloudDevicesPage> createState() =>
      _CloudDevicesPageState();
}

class _CloudDevicesPageState extends State<CloudDevicesPage> {
  bool _busy = false;
  String? _readingDeviceId;
  late final _catalogStream = CloudDeviceService.instance.watchFirmwareCatalog();
	
	String _errorText(Object error, bool tr) {
  final message = error.toString();

  if (message.contains('INVALID_DEVICE_ID')) return tr ? 'Geçersiz cihaz kimliği.' : 'Invalid device ID.';
  if (message.contains('INVALID_FIRMWARE_VERSION')) return tr ? 'Geçersiz firmware versiyonu.' : 'Invalid firmware version.';
  if (message.contains('INVALID_CODE')) {
    return tr
        ? 'Geçersiz eşleştirme kodu.'
        : 'Invalid pairing code.';
  }

  if (message.contains('DEVICE_NOT_FOUND')) {
    return tr ? 'Cihaz bulunamadı.' : 'Device not found.';
  }

  if (message.contains('AUTH_REQUIRED') ||
      message.contains('ACCOUNT_CHANGED')) {
    return tr
        ? 'Lütfen tekrar giriş yapın.'
        : 'Please sign in again.';
  }

  if (message.contains('ACCESS_DENIED')) {
    return tr ? 'Erişim reddedildi.' : 'Access denied.';
  }

  if (message.contains('RATE_LIMIT')) {
    return tr
        ? 'Çok fazla istek. Daha sonra tekrar deneyin.'
        : 'Too many requests. Try again later.';
  }

  if (message.contains('TIMEOUT') ||
      error is TimeoutException) {
    return tr
        ? 'İşlem zaman aşımına uğradı. Cihaz listesini kontrol edin.'
        : 'Request timed out. Check your device list.';
  }

  if (message.contains('NETWORK_ERROR')) {
    return tr
        ? 'İnternet bağlantısını kontrol edin.'
        : 'Check your internet connection.';
  }

  return tr
      ? 'Cihaz eklenemedi. Tekrar deneyin.'
      : 'Unable to add device. Please try again.';
}

Future<void> _addDevice(BuildContext context, bool tr) async {
  if (_busy) return;

  final uid = FirebaseAuth.instance.currentUser?.uid;
  if (uid == null) return;

  setState(() => _busy = true);

  try {
    String code = '';
    String deviceId = '';
    String firmwareVersion = '';

    final pairingCode = await showDialog<String>(
      context: context,
      builder: (dialogContext) => AlertDialog(
        title: Text(tr ? 'Cihaz Ekle' : 'Add Device'),
        content: SingleChildScrollView(child: Column(
          mainAxisSize: MainAxisSize.min,
          children: [
            TextField(
              textCapitalization: TextCapitalization.characters,
              autocorrect: false,
              maxLength: 12,
              onChanged: (value) => deviceId = value,
              decoration: InputDecoration(labelText: tr ? 'Cihaz Kimliği' : 'Device ID'),
            ),
            TextField(
              autocorrect: false,
              maxLength: 11,
              onChanged: (value) => firmwareVersion = value,
              decoration: const InputDecoration(labelText: 'Firmware', hintText: '0.1.0'),
            ),
            TextField(
          autofocus: true,
          textCapitalization: TextCapitalization.characters,
          autocorrect: false,
          maxLength: 19,
          onChanged: (value) => code = value,
          decoration: InputDecoration(
            labelText: tr ? 'Eşleştirme Kodu' : 'Pairing Code',
            hintText: 'XXXX-XXXX-XXXX-XXXX',
          ),
        ),
          ],
        )),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(dialogContext),
            child: Text(tr ? 'İptal' : 'Cancel'),
          ),
          FilledButton(
            onPressed: () => Navigator.pop(dialogContext, code),
            child: Text(tr ? 'Ekle' : 'Add'),
          ),
        ],
      ),
    );

    if (pairingCode == null || !context.mounted) return;

    if (FirebaseAuth.instance.currentUser?.uid != uid) {
      return;
    }

    await CloudDeviceService.instance.pairDevice(pairingCode,
      deviceId: deviceId.trim().toUpperCase(),
      firmwareVersion: firmwareVersion.trim(),
    );

    if (!context.mounted ||
        FirebaseAuth.instance.currentUser?.uid != uid) {
      return;
    }

    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(
        content: Text(
          tr ? 'Cihaz eklendi.' : 'Device added.',
        ),
      ),
    );
  } catch (e) {
    if (!context.mounted ||
        FirebaseAuth.instance.currentUser?.uid != uid) {
      return;
    }

    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(content: Text(_errorText(e, tr))),
    );
  } finally {
    if (mounted) {
      setState(() => _busy = false);
    }
  }
}
Future<void> _renameDevice(
  String deviceId,
  String deviceName,
  bool tr,
  String uid,
) async {
  if (_busy ||
      FirebaseAuth.instance.currentUser?.uid != uid) {
    return;
  }

  setState(() => _busy = true);

  String name = deviceName;

  try {
    final newName = await showDialog<String>(
      context: context,
      builder: (dialogContext) => AlertDialog(
        title: Text(
          tr ? 'İsim Değiştir' : 'Rename Device',
        ),
        content: TextFormField(
          initialValue: deviceName,
          autofocus: true,
          maxLength: 64,
          onChanged: (value) => name = value,
          decoration: InputDecoration(
            labelText: tr ? 'Cihaz Adı' : 'Device Name',
          ),
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(dialogContext),
            child: Text(tr ? 'İptal' : 'Cancel'),
          ),
          FilledButton(
            onPressed: () =>
                Navigator.pop(dialogContext, name.trim()),
            child: Text(tr ? 'Kaydet' : 'Save'),
          ),
        ],
      ),
    );

    if (newName == null ||
        newName == deviceName ||
        !mounted ||
        FirebaseAuth.instance.currentUser?.uid != uid) {
      return;
    }

    if (newName.isEmpty || newName.length > 64) {
      throw FormatException('INVALID_NAME');
    }

    await CloudDeviceService.instance
        .renameDevice(deviceId, newName);

    if (!mounted ||
        FirebaseAuth.instance.currentUser?.uid != uid) {
      return;
    }

    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(
        content: Text(
          tr ? 'Cihaz adı güncellendi.' : 'Device renamed.',
        ),
      ),
    );
  } catch (e) {
    if (!mounted ||
        FirebaseAuth.instance.currentUser?.uid != uid) {
      return;
    }

    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(
        content: Text(
          e.toString().contains('INVALID_NAME')
              ? (tr ? 'Geçersiz cihaz adı.' : 'Invalid device name.')
              : (tr
                  ? 'Cihaz adı güncellenemedi.'
                  : 'Unable to rename device.'),
        ),
      ),
    );
  } finally {
    if (mounted) {
      setState(() => _busy = false);
    }
  }
}
Future<void> _removeDevice(
  String deviceId,
  String deviceName,
  bool tr,
  String uid,
) async {
  if (_busy ||
      FirebaseAuth.instance.currentUser?.uid != uid) {
    return;
  }

  setState(() => _busy = true);

  try {
    final confirmed = await showDialog<bool>(
      context: context,
      builder: (dialogContext) => AlertDialog(
        title: Text(
          tr ? 'Cihazı Kaldır' : 'Remove Device',
        ),
        content: Text(
          tr
              ? '$deviceName hesabınızdan kaldırılsın mı?'
              : 'Remove $deviceName from your account?',
        ),
        actions: [
          TextButton(
            onPressed: () =>
                Navigator.pop(dialogContext, false),
            child: Text(tr ? 'İptal' : 'Cancel'),
          ),
          FilledButton(
            onPressed: () =>
                Navigator.pop(dialogContext, true),
            child: Text(tr ? 'Kaldır' : 'Remove'),
          ),
        ],
      ),
    );

    if (confirmed != true ||
        !mounted ||
        FirebaseAuth.instance.currentUser?.uid != uid) {
      return;
    }

    await CloudDeviceService.instance
        .unpairDevice(deviceId);

    if (!mounted ||
        FirebaseAuth.instance.currentUser?.uid != uid) {
      return;
    }

    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(
        content: Text(
          tr ? 'Cihaz kaldırıldı.' : 'Device removed.',
        ),
      ),
    );
  } catch (e) {
    if (!mounted ||
        FirebaseAuth.instance.currentUser?.uid != uid) {
      return;
    }

    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(
        content: Text(
          tr
              ? 'Kaldırma işlemi doğrulanamadı. Cihaz listesini kontrol edin.'
              : 'Unable to confirm removal. Check your device list.',
        ),
      ),
    );
  } finally {
    if (mounted) {
      setState(() => _busy = false);
    }
  }
}
  Future<void> _readCurrentProgram(String deviceId, int offset, String uid, bool tr) async {
    if (_busy || FirebaseAuth.instance.currentUser?.uid != uid) return;
    setState(() { _busy = true; _readingDeviceId = deviceId; });
    try {
      final program = await CloudDeviceService.instance
          .readCurrentDeviceProgram(deviceId, serverOffset: offset);
      if (!mounted || FirebaseAuth.instance.currentUser?.uid != uid ||
          ModalRoute.of(context)?.isCurrent != true) return;
      Navigator.of(context).pop(program);
    } catch (error) {
      if (!mounted || FirebaseAuth.instance.currentUser?.uid != uid) return;
      ScaffoldMessenger.of(context).showSnackBar(
        SnackBar(content: Text(CloudDeviceService.programReadError(error, tr))),
      );
    } finally {
      if (mounted) setState(() { _busy = false; _readingDeviceId = null; });
    }
  }

  Future<void> _openMonitor(String deviceId, String name, String uid) async {
    if (_busy || FirebaseAuth.instance.currentUser?.uid != uid) return;
    final program = await Navigator.of(context).push<ControlProgram>(
      MaterialPageRoute<ControlProgram>(
        builder: (_) => CloudLiveMonitorPage(deviceId: deviceId, deviceName: name),
      ),
    );
    if (!mounted || program == null || FirebaseAuth.instance.currentUser?.uid != uid ||
        ModalRoute.of(context)?.isCurrent != true) return;
    Navigator.of(context).pop(program);
  }

  @override
  Widget build(BuildContext context) {
    final tr = AppPreferences.instance.isTurkish;

    return Scaffold(
      appBar: AppBar(
  title: Text(widget.programPicker
      ? (tr ? 'Buluttan Program Al' : 'Read Cloud Program')
      : (tr ? 'Cihazlarım' : 'My Devices')),
  actions: [
    StreamBuilder<User?>(
      stream: FirebaseAuth.instance.authStateChanges(),
      initialData: FirebaseAuth.instance.currentUser,
      builder: (context, snapshot) {
        if (snapshot.data == null) {
          return const SizedBox.shrink();
        }

        return IconButton(
  tooltip: tr ? 'Cihaz Ekle' : 'Add Device',
  icon: _busy
      ? const SizedBox(
          width: 22,
          height: 22,
          child: CircularProgressIndicator(
            strokeWidth: 2,
          ),
        )
      : const Icon(Icons.add),
  onPressed: _busy
      ? null
      : () => _addDevice(context, tr),
);
      },
    ),
  ],
),
      body: StreamBuilder<User?>(
        stream: FirebaseAuth.instance.authStateChanges(),
        initialData: FirebaseAuth.instance.currentUser,
        builder: (context, authSnapshot) {
          final user = authSnapshot.data;

          if (user == null) {
            return Center(
              child: Text(
                tr
                    ? 'Lütfen hesabınıza giriş yapın.'
                    : 'Please sign in to your account.',
              ),
            );
          }

          return StreamBuilder<QuerySnapshot<Map<String, dynamic>>>(
            key: ValueKey(user.uid),
            stream: CloudDeviceService.instance.watchDevices(),
            builder: (context, snapshot) {
              if (snapshot.hasError) {
                return Center(
                  child: Text(
                    tr
                        ? 'Cihazlar okunamadı.'
                        : 'Unable to load devices.',
                  ),
                );
              }

              if (!snapshot.hasData) {
                return const Center(
                  child: CircularProgressIndicator(),
                );
              }

              final devices = snapshot.data!.docs;

              if (devices.isEmpty) {
                return Center(
                  child: Text(
                    tr
                        ? 'Henüz kayıtlı cihazınız yok.'
                        : 'You have no registered devices.',
                  ),
                );
              }

              return StreamBuilder<QuerySnapshot<Map<String, dynamic>>>(
                stream: _catalogStream,
                builder: (context, catalogSnapshot) {
                  final catalog = catalogSnapshot.hasError ? null : catalogSnapshot.data;
                  return ListView.builder(
                padding: const EdgeInsets.all(16),
                itemCount: devices.length,
                itemBuilder: (context, index) {
                  final device = devices[index];
                  final data = device.data();
                  final update = catalog == null ? null :
                      CloudDeviceService.latestFirmware(data, catalog.docs);
                  final permissions = data['permissions'];
                  final canMonitor = permissions is Map && permissions['monitor'] == true;

                  return Card(
                    child: ListTile(
                      leading: const Icon(
                        Icons.settings_input_component_outlined,
                      ),
                      title: Text(
                        data['name']?.toString() ?? device.id,
                      ),
                      subtitle: Column(
  crossAxisAlignment: CrossAxisAlignment.start,
  children: [
    Text(device.id),
    Text('Firmware: ${data["firmwareVersion"] ?? (tr ? "Bilinmiyor" : "Unknown")}'),
    if (update != null)
      InkWell(
        onTap: _busy ? null : () {
          if (FirebaseAuth.instance.currentUser?.uid != user.uid) return;
          Navigator.push(context, MaterialPageRoute(
            builder: (_) => FirmwareUpdatePage(
              deviceId: device.id,
              device: Map<String, dynamic>.unmodifiable(data),
              firmware: Map<String, dynamic>.unmodifiable(update),
            ),
          ));
        },
        child: Padding(
          padding: const EdgeInsets.symmetric(vertical: 6),
          child: Text('${tr ? "Güncelle" : "Update"} (${update["version"]})',
            style: const TextStyle(color: Colors.red, fontWeight: FontWeight.bold)),
        ),
      )
    else if (catalogSnapshot.hasError)
      Text(tr ? 'Güncelleme kontrolü yapılamadı' : 'Update check unavailable'),
    if (canMonitor) _CloudDeviceStatus(
      key: ValueKey('${user.uid}/${device.id}'),
      deviceId: device.id,
      busy: _busy,
      reading: _readingDeviceId == device.id,
      tr: tr,
      onReadProgram: (offset) => _readCurrentProgram(device.id, offset, user.uid, tr),
    ) else Text(tr ? 'Uzaktan izleme aktif değil' : 'Remote monitoring inactive'),
  ],
),
											trailing: PopupMenuButton<String>(
  enabled: !_busy,
  onSelected: (value) {
    final name = data['name']?.toString() ?? device.id;

    if (value == 'rename') {
      _renameDevice(device.id, name, tr, user.uid);
    } else if (value == 'remove') {
      _removeDevice(device.id, name, tr, user.uid);
    }
  },
  itemBuilder: (_) => [
    PopupMenuItem<String>(
      value: 'rename',
      child: Row(
        children: [
          const Icon(Icons.edit_outlined),
          const SizedBox(width: 12),
          Text(tr ? 'İsim Değiştir' : 'Rename Device'),
        ],
      ),
    ),
    PopupMenuItem<String>(
      value: 'remove',
      child: Row(
        children: [
          const Icon(Icons.delete_outline),
          const SizedBox(width: 12),
          Text(tr ? 'Cihazı Kaldır' : 'Remove Device'),
        ],
      ),
    ),
  ],
),
											onTap: !canMonitor || _busy ? null : () => _openMonitor(
  device.id, data['name']?.toString() ?? device.id, user.uid,
),
                    ),
                  );
                },
              );
                },
              );
            },
          );
        },
      ),
    );
  }
}
class _CloudDeviceStatus extends StatefulWidget {
  final String deviceId;
  final bool busy;
  final bool reading;
  final bool tr;
  final ValueChanged<int> onReadProgram;

  const _CloudDeviceStatus({
    super.key,
    required this.deviceId,
    required this.busy,
    required this.reading,
    required this.tr,
    required this.onReadProgram,
  });

  @override
  State<_CloudDeviceStatus> createState() =>
      _CloudDeviceStatusState();
}

class _CloudDeviceStatusState
    extends State<_CloudDeviceStatus> {

  StreamSubscription<DatabaseEvent>? _liveSubscription;
  StreamSubscription<int>? _offsetSubscription;

  Timer? _timer;

  int? _lastSeen;
  int? _serverTimeOffset;

  bool _received = false;
  bool _error = false;

  @override
  void initState() {
    super.initState();

    final service = CloudDeviceService.instance;

    _liveSubscription = service
        .watchLiveData(widget.deviceId)
        .listen((event) {
      if (!mounted) return;

      final data = event.snapshot.value;
      final lastSeen =
          data is Map ? data['lastSeen'] : null;

      setState(() {
        _received = true;
        _error = false;
        _lastSeen =
            lastSeen is num ? lastSeen.toInt() : null;
      });
    }, onError: (Object error) {
      if (!mounted) return;

      setState(() {
        _error = true;
        _lastSeen = null;
      });
    });

    _offsetSubscription =
        service.watchServerTimeOffset().listen(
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
    _liveSubscription?.cancel();
    _offsetSubscription?.cancel();

    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    String status = 'SYNC...';
    Color color = Colors.grey;

    if (_error) {
      status = 'UNKNOWN';
      color = Colors.orange;
    } else if (_received &&
        _serverTimeOffset != null) {

      final age = _lastSeen == null
          ? null
          : DateTime.now().millisecondsSinceEpoch +
              _serverTimeOffset! -
              _lastSeen!;

      final online =
          age != null && age >= -1000 && age < 30000;

      status = online ? 'ONLINE' : 'OFFLINE';
      color = online ? Colors.green : Colors.red;
    }

    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Row(
          mainAxisSize: MainAxisSize.min,
          children: [
        Icon(
          Icons.circle,
          size: 9,
          color: color,
        ),
        const SizedBox(width: 6),
        Text(
          status,
          style: TextStyle(
            color: color,
            fontSize: 12,
            fontWeight: FontWeight.bold,
          ),
        ),
          ],
        ),
        const SizedBox(height: 6),
        OutlinedButton.icon(
          onPressed: status == 'ONLINE' && !widget.busy && _serverTimeOffset != null
              ? () => widget.onReadProgram(_serverTimeOffset!) : null,
          icon: widget.reading
              ? const SizedBox(width: 18, height: 18,
                  child: CircularProgressIndicator(strokeWidth: 2))
              : const Icon(Icons.cloud_download_outlined, size: 18),
          label: Text(widget.reading
              ? (widget.tr ? 'Program alınıyor...' : 'Reading program...')
              : (widget.tr ? 'Cihazdan Program Al' : 'Read Device Program')),
        ),
      ],
    );
  }
}