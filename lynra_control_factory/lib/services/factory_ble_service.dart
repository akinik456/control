import 'dart:async';
import 'dart:io';
import 'dart:convert';
import 'package:flutter/foundation.dart';
import 'package:flutter_blue_plus/flutter_blue_plus.dart';

class FactoryBleService extends ChangeNotifier {
  static const String serviceUuid =
      '8d21a100-64c2-4c3a-9d1e-123456789abc';

  static const String writeUuid =
      '8d21a101-64c2-4c3a-9d1e-123456789abc';

  static const String notifyUuid =
      '8d21a102-64c2-4c3a-9d1e-123456789abc';

  bool get busy => _pendingResponse != null;

  Future<int> readWifiState() async {
    if (!isConnected) throw StateError('Cihaz bağlı değil.');
    final data = await request(0x6A, 0x6B, []);
    if (data.length != 1 || data[0] > 6) {
      throw const FormatException('Geçersiz Wi-Fi durumu.');
    }
    return data[0];
  }

  int _nextSeq = 1;
bool scanning = false;
Completer<void>? _scanStarted;
Completer<void>? _scanFinished;
bool connecting = false;
bool isConnected = false;
StreamSubscription<List<int>>? _notifySubscription;

StreamSubscription<BluetoothConnectionState>?
    _connectionSubscription;

Completer<List<int>>? _pendingResponse;

int? _pendingSeq;
int? _pendingType;
String status = 'Disconnected';

final List<ScanResult> devices = [];

BluetoothDevice? selectedDevice;
BluetoothDevice? connectedDevice;
BluetoothCharacteristic? connectedRx;

Future<void> scan() async {
  if (scanning || connecting || isConnected) return;

  scanning = true;
  final started = _scanStarted = Completer<void>();
  final finished = _scanFinished = Completer<void>();
  devices.clear();
  selectedDevice = null;
  status = 'Scanning...';

  notifyListeners();

  final subscription =
      FlutterBluePlus.scanResults.listen((results) {
    devices
      ..clear()
      ..addAll(results.where((r) =>
          r.advertisementData.advName == 'LynraControl' ||
          r.device.platformName == 'LynraControl'));

    notifyListeners();
  });

  try {
    await FlutterBluePlus.startScan(
      timeout: const Duration(seconds: 8),
    );

    started.complete();
    await FlutterBluePlus.isScanning
        .where((v) => !v)
        .first;

    if (!connecting) status = '${devices.length} device(s) found';
  } catch (e) {
    if (!connecting) status = 'Scan error: $e';
  } finally {
    if (!started.isCompleted) started.complete();
    try {
      await subscription.cancel();
    } finally {
      scanning = false;
      finished.complete();
      _scanStarted = null;
      _scanFinished = null;
      notifyListeners();
    }
  }
}

void selectDevice(BluetoothDevice device) {
  selectedDevice = device;
  notifyListeners();
}
  int calculateCRC32(List<int> data) {
    int crc = 0xFFFFFFFF;

    for (final byte in data) {
      crc ^= byte;

      for (int i = 0; i < 8; i++) {
        crc = (crc & 1) != 0
            ? (crc >> 1) ^ 0xEDB88320
            : crc >> 1;
      }
    }

    return (crc ^ 0xFFFFFFFF) & 0xFFFFFFFF;
  }

  List<int> buildFrame(
      int type, int seq, List<int> payload) {

    final frame = List<int>.filled(
        27 + payload.length, 0);

    frame[0] = 0x4C;
    frame[1] = 0x43;
    frame[2] = 1;
    frame[3] = 23;
    frame[16] = type;

    for (int i = 0; i < 4; i++) {
      frame[17 + i] = (seq >> (8 * i)) & 0xFF;
    }

    frame[21] = payload.length & 0xFF;
    frame[22] = (payload.length >> 8) & 0xFF;

    frame.setRange(23, 23 + payload.length, payload);

    final crc = calculateCRC32(
        frame.sublist(2, 23 + payload.length));

    final offset = 23 + payload.length;

    for (int i = 0; i < 4; i++) {
      frame[offset + i] = (crc >> (8 * i)) & 0xFF;
    }

    return frame;
  }

  bool verifyFrame(List<int> data) {
    if (data.length < 27 ||
        data[0] != 0x4C ||
        data[1] != 0x43 ||
        data[2] != 1 ||
        data[3] != 23) {
      return false;
    }

    final length = data[21] | (data[22] << 8);

    if (data.length != 27 + length) {
      return false;
    }

    final offset = data.length - 4;

    final receivedCRC =
        data[offset] |
        (data[offset + 1] << 8) |
        (data[offset + 2] << 16) |
        (data[offset + 3] << 24);

    return receivedCRC ==
        calculateCRC32(data.sublist(2, offset));
  }
	
void handleNotification(List<int> data) {
  if (!verifyFrame(data)) return;

  final type = data[16];

  final seq = data[17] |
      (data[18] << 8) |
      (data[19] << 16) |
      (data[20] << 24);

  final response = _pendingResponse;

  if (seq == _pendingSeq &&
      type == _pendingType &&
      response != null &&
      !response.isCompleted) {

    response.complete(
      data.sublist(23, data.length - 4),
    );
  }
}	
Future<List<int>> request(
  int type,
  int responseType,
  List<int> payload,
) async {
  final rx = connectedRx;

  if (rx == null || _pendingResponse != null) {
    throw StateError('BLE not ready');
  }

  final seq = _nextSeq++;
  final response = Completer<List<int>>();

  _pendingSeq = seq;
  _pendingType = responseType;
  _pendingResponse = response;

  try {
    await rx.write(buildFrame(type, seq, payload));

    return await response.future.timeout(
      const Duration(seconds: 3),
    );
  } finally {
    _pendingSeq = null;
    _pendingType = null;
    _pendingResponse = null;
  }
}	
Future<void> connect() async {
  final device = selectedDevice;

  if (device == null ||
      connecting ||
      isConnected ||
      _disposed) return;

  connecting = true;
  status = 'Connecting...';
  notifyListeners();

  try {
    final started = _scanStarted;
    final finished = _scanFinished;
    if (started != null && finished != null) {
      await started.future;
      if (scanning) await FlutterBluePlus.stopScan();
      await finished.future;
    }
    if (_disposed) return;
    connectedDevice = device;

    await device.connect(
      license: License.free,
      timeout: const Duration(seconds: 10),
    );

    if (Platform.isAndroid) {
      await device.requestMtu(247);
    }

    final services = await device.discoverServices();

    final service = services.firstWhere(
      (s) => s.uuid.toString() == serviceUuid,
    );

    connectedRx = service.characteristics.firstWhere(
      (c) => c.uuid.toString() == writeUuid,
    );

    final tx = service.characteristics.firstWhere(
      (c) => c.uuid.toString() == notifyUuid,
    );

    await _notifySubscription?.cancel();

    _notifySubscription =
        tx.onValueReceived.listen(handleNotification);

    await tx.setNotifyValue(true);

    _nextSeq = 1;

    await request(0x01, 0x02, []);

    await _connectionSubscription?.cancel();

    _connectionSubscription =
        device.connectionState.listen((state) {
      if (state == BluetoothConnectionState.disconnected) {
        connectedDevice = null;
        connectedRx = null;
        isConnected = false;
        status = 'Disconnected';
        notifyListeners();
      }
    });

    if (_disposed || !device.isConnected) {
      throw StateError('Connection closed');
    }

    isConnected = true;
    status = 'Connected - HELLO OK';

  } catch (e) {
    await _notifySubscription?.cancel();
    await _connectionSubscription?.cancel();

    try {
      await device.disconnect();
    } catch (_) {}

    connectedDevice = null;
    connectedRx = null;
    isConnected = false;
    status = 'Connection error: $e';

  } finally {
    connecting = false;
    notifyListeners();
  }
}
Future<void> disconnect() async {
  final device = connectedDevice;

  if (device == null ||
      connecting ||
      _pendingResponse != null) return;

  connecting = true;
  notifyListeners();

  try {
    await device.disconnect();
  } catch (e) {
    status = 'Disconnect error: $e';
  } finally {
    await _notifySubscription?.cancel();
    await _connectionSubscription?.cancel();

    _notifySubscription = null;
    _connectionSubscription = null;

    connectedDevice = null;
    connectedRx = null;

    isConnected = false;
    connecting = false;

    status = 'Disconnected';

    notifyListeners();
  }
}
	bool _disposed = false;

@override
void notifyListeners() {
  if (!_disposed) {
    super.notifyListeners();
  }
}
Future<String> readDeviceId() async {
  if (!isConnected) {
    throw StateError('Cihaz bağlı değil.');
  }

  final data = await request(0x62, 0x63, []);

  if (data.length != 6) {
    throw const FormatException('Geçersiz cihaz kimliği.');
  }

  return data
      .map((b) => b.toRadixString(16).padLeft(2, '0'))
      .join()
      .toUpperCase();
}
Future<String> readPairingCode() async {
  final data = await request(0x60, 0x61, []);
  final code = ascii.decode(data);
  if (!RegExp(r'^[A-HJ-NP-Z2-9]{4}(-[A-HJ-NP-Z2-9]{4}){3}$').hasMatch(code)) throw StateError('Geçersiz pairing code.');
  return code;
}

Future<bool> readProductionStatus() async {
  if (!isConnected) throw StateError('Cihaz bağlı değil.');
  final data = await request(0x72, 0x73, []);
  if (data.length != 1 || data[0] > 1) {
    throw const FormatException('Geçersiz üretim durumu.');
  }
  return data[0] == 1;
}

// Caller must persist the production record on the server before sending.
Future<bool> activateProduction(List<int> record) async {
  final device = connectedDevice;
  final rx = connectedRx;
  if (!isConnected || device == null || rx == null || busy) {
    throw StateError('BLE not ready');
  }
  if (record.length < 82 || record.length > 512 ||
      record.any((b) => b < 0 || b > 255)) {
    throw const FormatException('Geçersiz üretim kaydı.');
  }
  bool sameConnection() => isConnected && identical(connectedDevice, device) &&
      identical(connectedRx, rx);
  List<int> le16(int n) => [n & 255, (n >> 8) & 255];
  Future<bool> command(int type, List<int> payload, int expected) async {
    for (var attempt = 0; attempt < 3; attempt++) {
      if (!sameConnection()) throw StateError('BLE bağlantısı değişti.');
      try {
        debugPrint('PRODUCTION BLE: command=0x${type.toRadixString(16)} attempt=${attempt + 1} expectedOffset=$expected');
        final data = await request(type, type + 1, payload);
        debugPrint('PRODUCTION BLE: response=$data');
        if (!sameConnection()) throw StateError('BLE bağlantısı değişti.');
        if (data.length != 3 || data[0] > 1) {
          throw const FormatException('Geçersiz üretim cevabı.');
        }
        if (data[0] == 0) return false;
        if ((data[1] | (data[2] << 8)) != expected) {
          throw const FormatException('Üretim aktarım offset hatası.');
        }
        return true;
      } on TimeoutException {
        if (attempt == 2) rethrow;
      }
    }
    return false;
  }
  var committed = false;
  try {
    if (!await command(0x74, le16(record.length), 0)) return false;
    // Keep frames within the existing 247-byte MTU protocol limit.
    for (var offset = 0; offset < record.length;) {
      final end = offset + 200 < record.length ? offset + 200 : record.length;
      if (!await command(0x80, [...le16(offset), ...record.sublist(offset, end)], end)) {
        return false;
      }
      offset = end;
    }
    committed = await command(0x82, [], record.length);
    return committed;
  } finally {
    if (!committed && sameConnection()) {
      try { await command(0x84, [], 0); } catch (_) {}
    }
  }
}

Future<void> restartDevice() async {
  if (!isConnected) throw StateError('Cihaz bağlı değil.');
  final data = await request(0x38, 0x02, []);
  if (data.isNotEmpty) throw const FormatException('Geçersiz restart cevabı.');
}

Future<bool> readWifiLicense() async {
  if (!isConnected) {
    throw StateError('Cihaz bağlı değil.');
  }

  final data = await request(0x64, 0x65, []);

  if (data.length != 1 || data[0] > 1) {
    throw const FormatException('Geçersiz lisans durumu.');
  }

  return data[0] == 1;
}
Future<bool> activateWifiLicense(String code) async {
  if (!isConnected) {
    throw StateError('Cihaz bağlı değil.');
  }

  if (!RegExp(r'^[A-Za-z0-9_-]{86}$').hasMatch(code)) {
    throw const FormatException('Geçersiz aktivasyon kodu.');
  }

  final data = await request(
    0x66,
    0x67,
    code.codeUnits,
  );

  if (data.length != 1 || data[0] > 1) {
    throw const FormatException('Geçersiz aktivasyon cevabı.');
  }

  return data[0] == 1;
}
Future<bool> saveWifiConfig(
  String ssid,
  String password,
) async {
  if (!isConnected) {
    throw StateError('Cihaz bağlı değil.');
  }

  final ssidBytes = utf8.encode(ssid);
  final passwordBytes = utf8.encode(password);

  if (ssidBytes.isEmpty || ssidBytes.length > 32) {
    throw const FormatException(
      'SSID 1-32 byte olmalıdır.',
    );
  }

  if (passwordBytes.length > 63) {
    throw const FormatException(
      'Şifre en fazla 63 byte olabilir.',
    );
  }

  if (ssidBytes.contains(0) ||
      passwordBytes.contains(0)) {
    throw const FormatException(
      'Geçersiz karakter.',
    );
  }

  final payload = <int>[
    ssidBytes.length,
    passwordBytes.length,
    ...ssidBytes,
    ...passwordBytes,
  ];

  final data = await request(
    0x68,
    0x69,
    payload,
  );

  if (data.length != 1 || data[0] > 1) {
    throw const FormatException(
      'Geçersiz Wi-Fi yapılandırma cevabı.',
    );
  }

  return data[0] == 1;
}
@override
void dispose() {
  _disposed = true;

  if (scanning) {
    unawaited(FlutterBluePlus.stopScan());
  }

  _notifySubscription?.cancel();
  _connectionSubscription?.cancel();
  connectedDevice?.disconnect();

  super.dispose();
}
}