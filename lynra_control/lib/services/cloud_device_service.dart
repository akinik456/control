import 'dart:math';
import 'dart:typed_data';
import 'package:crypto/crypto.dart';
import 'package:firebase_auth/firebase_auth.dart';
import 'package:cloud_firestore/cloud_firestore.dart';
import 'dart:async';
import 'dart:convert';
import 'package:http/http.dart' as http;
import 'package:firebase_database/firebase_database.dart';

class CloudDeviceService {
  CloudDeviceService._();

  static final instance = CloudDeviceService._();

  final FirebaseAuth _auth = FirebaseAuth.instance;
  final FirebaseFirestore _db = FirebaseFirestore.instance;

  Future<({Uint8List image, Uint8List manifest})> downloadFirmware(
      Map<String, dynamic> device, Map<String, dynamic> firmware) async {
    final current = _versionCode(device['firmwareVersion']);
    final version = _versionCode(firmware['version']);
    final size = firmware['size'];
    final target = firmware['target'];
    final profiles = firmware['hardwareProfiles'];
    if (current == null || version == null || version <= current ||
        device['firmwareVersionCode'] != current || firmware['versionCode'] != version ||
        !compatibleFirmware(device, firmware) || size is! int || size < 24 || size > 4194304) {
      throw const FormatException('Invalid firmware catalog');
    }
    final path = 'firmware/profile/$target/${firmware['version']}/firmware.bin';
    if (firmware['storagePath'] != path) throw const FormatException('Invalid storage path');
    final manifest = base64Decode(firmware['manifest'] as String);
    if (manifest.length != 170) throw const FormatException('Invalid manifest length');
    final bytes = ByteData.sublistView(manifest);
    final count = manifest[9];
    if (count < 1 || count > 16 || count != (profiles as List).length) {
      throw const FormatException('Invalid profile count');
    }
    for (var i = 0; i < 16; i++) {
      final id = bytes.getUint32(10 + 4*i, Endian.little);
      if (id != (i < count ? profiles[i] : 0)) throw const FormatException('Manifest profile mismatch');
    }
    final digest = manifest.sublist(74,106).map((b)=>b.toRadixString(16).padLeft(2,'0')).join();
    if (bytes.getUint32(0, Endian.little) != size ||
        bytes.getUint32(4, Endian.little) != version ||
        manifest[8] != (target == 'ESP32' ? 1 : 2) ||
        firmware['sha256'] != digest ||
        firmware['signature'] != base64Encode(manifest.sublist(106))) {
      throw const FormatException('Manifest/catalog mismatch');
    }
    final client = http.Client();
    try {
      final url = Uri.parse('https://firebasestorage.googleapis.com/v0/b/lynracontrol.firebasestorage.app/o/${Uri.encodeComponent(path)}?alt=media');
      final response = await client.send(http.Request('GET', url)).timeout(const Duration(seconds: 30));
      if (response.statusCode != 200) throw StateError('Storage HTTP ${response.statusCode}');
      final buffer = BytesBuilder(copy: false);
      await for (final chunk in response.stream.timeout(const Duration(seconds: 30))) {
        if (buffer.length + chunk.length > size) throw const FormatException('Firmware size mismatch');
        buffer.add(chunk);
      }
      final image = buffer.takeBytes();
      if (image.length != size || sha256.convert(image).toString() != digest ||
          image[0] != 0xe9 || ByteData.sublistView(image).getUint16(12, Endian.little) != (target == 'ESP32' ? 0 : 9)) {
        throw const FormatException('Firmware integrity check failed');
      }
      return (image: image, manifest: manifest);
    } finally { client.close(); }
  }

  Future<void> updateDeviceFirmwareVersion({required String expectedUid,
    required String deviceId, required String pairingCode,
    required String firmwareVersion}) async {
    final user = _auth.currentUser;
    final code = _versionCode(firmwareVersion);
    if (user == null || user.uid != expectedUid || code == null) throw StateError('Invalid account or version');
    final token = await user.getIdToken();
    if (token == null || token.isEmpty || _auth.currentUser?.uid != expectedUid) throw StateError('ACCOUNT_CHANGED');
    final response = await http.post(Uri.parse('https://europe-west1-lynracontrol.cloudfunctions.net/updateDeviceFirmwareVersion'),
      headers: {'Authorization': 'Bearer $token', 'Content-Type': 'application/json'},
      body: jsonEncode({'deviceId': deviceId, 'pairingCode': pairingCode,
        'firmwareVersion': firmwareVersion})).timeout(const Duration(seconds: 35));
    if (_auth.currentUser?.uid != expectedUid) throw StateError('ACCOUNT_CHANGED');
    if (response.statusCode != 200) throw StateError('Version sync HTTP ${response.statusCode}');
    final data = jsonDecode(response.body);
    if (data is! Map || data['ok'] != true || data['deviceId'] != deviceId ||
        data['firmwareVersion'] != firmwareVersion || data['firmwareVersionCode'] != code) throw StateError('INVALID_RESPONSE');
  }

  Future<({String url, DateTime expiresAt})> createFirmwareUpdateLink({
    required String deviceId, required String firmwareVersion,
  }) async {
    final user = _auth.currentUser;
    if (user == null) throw StateError('AUTH_REQUIRED');
    if (!RegExp(r'^[A-F0-9]{12}$').hasMatch(deviceId) ||
        _versionCode(firmwareVersion) == null) throw const FormatException('Invalid device or version');
    final token = await user.getIdToken();
    if (token == null || token.isEmpty || _auth.currentUser?.uid != user.uid) throw StateError('ACCOUNT_CHANGED');
    final response = await http.post(
      Uri.parse('https://europe-west1-lynracontrol.cloudfunctions.net/createFirmwareUpdateLink'),
      headers: {'Authorization': 'Bearer $token', 'Content-Type': 'application/json'},
      body: jsonEncode({'deviceId': deviceId, 'firmwareVersion': firmwareVersion}),
    ).timeout(const Duration(seconds: 35));
    if (_auth.currentUser?.uid != user.uid) throw StateError('ACCOUNT_CHANGED');
    if (response.statusCode != 200) throw StateError('Link HTTP ${response.statusCode}');
    final data = jsonDecode(response.body);
    if (data is! Map || data['ok'] != true || data['token'] is! String ||
        !RegExp(r'^[a-f0-9]{64}$').hasMatch(data['token'] as String) || data['expiresAt'] is! int) {
      throw StateError('INVALID_RESPONSE');
    }
    final expiry = DateTime.fromMillisecondsSinceEpoch(data['expiresAt'] as int);
    if (!expiry.isAfter(DateTime.now())) throw StateError('LINK_EXPIRED');
    return (url: Uri.https('lynra.app', '/firmware-update/').replace(fragment: data['token'] as String).toString(), expiresAt: expiry);
  }

  Stream<QuerySnapshot<Map<String, dynamic>>> watchFirmwareCatalog() =>
      _db.collection('firmwareCatalog')
          .where('published', isEqualTo: true).snapshots();

  static int? _versionCode(dynamic version) {
    if (version is! String ||
        !RegExp(r'^(?:0|[1-9]\d{0,2})\.(?:0|[1-9]\d{0,2})\.(?:0|[1-9]\d{0,2})$').hasMatch(version)) return null;
    final parts = version.split('.').map(int.parse).toList();
    if (parts.any((v) => v > 255)) return null;
    return (parts[0] << 16) | (parts[1] << 8) | parts[2];
  }

  static bool compatibleFirmware(Map<String, dynamic> device, Map<String, dynamic> firmware) {
    final profile = device['hardwareProfile'];
    final profiles = firmware['hardwareProfiles'];
    if (firmware['schemaVersion'] != 2 || firmware['published'] != true ||
        !['ESP32', 'ESP32-S3'].contains(device['target']) || firmware['target'] != device['target'] ||
        profile is! int || profile < 1 || profiles is! List || profiles.isEmpty || profiles.length > 16) return false;
    var previous = 0;
    for (final id in profiles) {
      if (id is! int || id <= previous || id > 0xffffffff) return false;
      previous = id;
    }
    return profiles.contains(profile);
  }

  static Map<String, dynamic>? latestFirmware(
      Map<String, dynamic> device,
      Iterable<QueryDocumentSnapshot<Map<String, dynamic>>> catalog) {
    final current = _versionCode(device['firmwareVersion']);
    if (current == null || device['firmwareVersionCode'] != current ||
        device['hardwareProfile'] is! int ||
        !['ESP32', 'ESP32-S3'].contains(device['target'])) return null;
    Map<String, dynamic>? best;
    int bestCode = current;
    for (final doc in catalog) {
      final fw = doc.data();
      if (!compatibleFirmware(device, fw)) continue;
      final code = _versionCode(fw['version']);
      if (code == null || fw['versionCode'] != code || code <= bestCode) continue;
      bestCode = code;
      best = fw;
    }
    return best;
  }

  Stream<QuerySnapshot<Map<String, dynamic>>> watchDevices() {
    final user = _auth.currentUser;

    if (user == null) {
      return Stream.error(
        StateError('Authentication required'),
      );
    }

    return _db
        .collection('users')
        .doc(user.uid)
        .collection('devices')
        .snapshots();
  }
	Future<String> pairDevice(String pairingCode, {
    required String deviceId,
    required String firmwareVersion,
    String? model,
    String? target,
    String? hardwareVersion,
  }) async {
  final user = _auth.currentUser;

  if (user == null) {
    throw StateError('AUTH_REQUIRED');
  }

  if (!RegExp(r'^[A-F0-9]{12}$').hasMatch(deviceId)) {
    throw FormatException('INVALID_DEVICE_ID');
  }
  if (!RegExp(r'^(?:0|[1-9]\d{0,2})\.(?:0|[1-9]\d{0,2})\.(?:0|[1-9]\d{0,2})$').hasMatch(firmwareVersion) ||
      firmwareVersion.split('.').any((v) => int.parse(v) > 255)) {
    throw FormatException('INVALID_FIRMWARE_VERSION');
  }
  final hasIdentity = model != null || target != null || hardwareVersion != null;
  if (hasIdentity && (model == null || hardwareVersion == null ||
      !RegExp(r'^[A-Za-z0-9_-]{1,31}$').hasMatch(model) ||
      !RegExp(r'^[A-Za-z0-9_-]{1,31}$').hasMatch(hardwareVersion) ||
      !['ESP32', 'ESP32-S3'].contains(target))) {
    throw const FormatException('INVALID_HARDWARE_IDENTITY');
  }
  final code = pairingCode.trim().toUpperCase();

  if (!RegExp(r'^[A-HJ-NP-Z2-9]{4}(-[A-HJ-NP-Z2-9]{4}){3}$')
      .hasMatch(code)) {
    throw FormatException('INVALID_CODE');
  }

  final token = await user.getIdToken();

  if (_auth.currentUser?.uid != user.uid) {
    throw StateError('ACCOUNT_CHANGED');
  }

  if (token == null || token.isEmpty) {
    throw StateError('AUTH_REQUIRED');
  }

  late final http.Response response;

  try {
    response = await http.post(
      Uri.parse(
        'https://europe-west1-lynracontrol.cloudfunctions.net/pairDevice',
      ),
      headers: {
        'Content-Type': 'application/json',
        'Authorization': 'Bearer $token',
      },
      body: jsonEncode({
        'pairingCode': code,
        'deviceId': deviceId,
        'firmwareVersion': firmwareVersion,
        if (hasIdentity) ...{'model': model, 'target': target, 'hardwareVersion': hardwareVersion},
      }),
    ).timeout(const Duration(seconds: 35));
  } on TimeoutException {
    throw Exception('TIMEOUT');
  } on http.ClientException {
    throw Exception('NETWORK_ERROR');
  }

  if (_auth.currentUser?.uid != user.uid) {
    throw StateError('ACCOUNT_CHANGED');
  }

  switch (response.statusCode) {
    case 401:
      throw Exception('AUTH_REQUIRED');
    case 403:
      throw Exception('ACCESS_DENIED');
    case 404:
      throw Exception('DEVICE_NOT_FOUND');
    case 429:
      throw Exception('RATE_LIMIT');
  }

  if (response.statusCode != 200) {
    throw Exception('SERVER_ERROR');
  }

  final data = jsonDecode(response.body);

  if (data is! Map<String, dynamic> ||
      data['ok'] != true ||
      data['deviceId'] != deviceId) {
    throw Exception('INVALID_RESPONSE');
  }

  return data['deviceId'] as String;
}
Future<void> renameDevice(
  String deviceId,
  String name,
) async {
  final user = _auth.currentUser;

  if (user == null) {
    throw StateError('AUTH_REQUIRED');
  }

  final newName = name.trim();

  if (newName.isEmpty || newName.length > 64) {
    throw FormatException('INVALID_NAME');
  }

  await _db
      .collection('users')
      .doc(user.uid)
      .collection('devices')
      .doc(deviceId)
      .update({
        'name': newName,
      });

  if (_auth.currentUser?.uid != user.uid) {
    throw StateError('ACCOUNT_CHANGED');
  }
}
Future<void> unpairDevice(String deviceId) async {
  final user = _auth.currentUser;

  if (user == null) {
    throw StateError('AUTH_REQUIRED');
  }

  if (!RegExp(r'^[0-9A-F]{12}$').hasMatch(deviceId)) {
    throw FormatException('INVALID_DEVICE_ID');
  }

  final token = await user.getIdToken();

  if (_auth.currentUser?.uid != user.uid) {
    throw StateError('ACCOUNT_CHANGED');
  }

  if (token == null || token.isEmpty) {
    throw StateError('AUTH_REQUIRED');
  }

  late final http.Response response;

  try {
    response = await http.post(
      Uri.parse(
        'https://europe-west1-lynracontrol.cloudfunctions.net/unpairDevice',
      ),
      headers: {
        'Content-Type': 'application/json',
        'Authorization': 'Bearer $token',
      },
      body: jsonEncode({
        'deviceId': deviceId,
      }),
    ).timeout(const Duration(seconds: 35));
  } on TimeoutException {
    throw Exception('TIMEOUT');
  } on http.ClientException {
    throw Exception('NETWORK_ERROR');
  }

  if (_auth.currentUser?.uid != user.uid) {
    throw StateError('ACCOUNT_CHANGED');
  }

  switch (response.statusCode) {
    case 401:
      throw Exception('AUTH_REQUIRED');
    case 403:
      throw Exception('ACCESS_DENIED');
    case 404:
      throw Exception('DEVICE_NOT_FOUND');
    case 429:
      throw Exception('RATE_LIMIT');
  }

  if (response.statusCode != 200) {
    throw Exception('SERVER_ERROR');
  }

  final data = jsonDecode(response.body);

  if (data is! Map<String, dynamic> ||
      data['ok'] != true ||
      data['deviceId'] != deviceId) {
    throw Exception('INVALID_RESPONSE');
  }
}
Stream<DatabaseEvent> watchLiveData(String deviceId) {
  final user = _auth.currentUser;

  if (user == null) {
    return Stream.error(
      StateError('AUTH_REQUIRED'),
    );
  }

  final database = FirebaseDatabase.instanceFor(
    app: _auth.app,
    databaseURL:
        'https://lynracontrol-default-rtdb.europe-west1.firebasedatabase.app',
  );

  return database
      .ref('devices/$deviceId/live')
      .onValue;
}	
Stream<DatabaseEvent> watchActionData(String deviceId) {
  final user = _auth.currentUser;

  if (user == null) {
    return Stream.error(
      StateError('AUTH_REQUIRED'),
    );
  }

  final database = FirebaseDatabase.instanceFor(
    app: _auth.app,
    databaseURL:
        'https://lynracontrol-default-rtdb.europe-west1.firebasedatabase.app',
  );

  return database
      .ref('devices/$deviceId/actions')
      .onValue;
}
Stream<DocumentSnapshot<Map<String, dynamic>>>
    watchDeviceProgram(String deviceId) {

  final user = _auth.currentUser;

  if (user == null) {
    return Stream.error(
      StateError('AUTH_REQUIRED'),
    );
  }

  return _db
      .collection('devices')
      .doc(deviceId)
      .collection('program')
      .doc('current')
      .snapshots();
}
Stream<int> watchServerTimeOffset() {
  final database = FirebaseDatabase.instanceFor(
    app: _auth.app,
    databaseURL:
        'https://lynracontrol-default-rtdb.europe-west1.firebasedatabase.app',
  );

  return database
      .ref('.info/serverTimeOffset')
      .onValue
      .map((event) {
        final value = event.snapshot.value;

        if (value is! num) {
          throw StateError('INVALID_SERVER_TIME_OFFSET');
        }

        return value.toInt();
      });
}

  final Set<String> _pendingCommands = {};

  Future<void> sendManualCommand(String deviceId, String type, {
    bool? value, int? index, required int serverOffset,
  }) async {
    final user = _auth.currentUser;
    if (user == null || !RegExp(r'^[A-F0-9]{12}$').hasMatch(deviceId)) {
      throw StateError('AUTH_REQUIRED');
    }
    if (!_pendingCommands.add(deviceId)) throw StateError('COMMAND_BUSY');
    try {
      final random = Random.secure();
      final id = List.generate(16, (_) => random.nextInt(256)
          .toRadixString(16).padLeft(2, '0')).join();
      final now = DateTime.now().millisecondsSinceEpoch + serverOffset;
      final token = await user.getIdToken();
      if (token == null || _auth.currentUser?.uid != user.uid ||
          DateTime.now().millisecondsSinceEpoch + serverOffset >= now + 10000) {
        throw StateError('SESSION_EXPIRED');
      }
        // REST avoids SDK offline write queues. Never retry an uncertain command.
        final response = await http.put(Uri.https(
          'lynracontrol-default-rtdb.europe-west1.firebasedatabase.app',
          '/devices/$deviceId/commands.json', {'auth': token}),
          headers: {'Content-Type': 'application/json'},
          body: jsonEncode({'id': id, 'type': type, 'createdAt': now,
            'expiresAt': now + 10000, if (value != null) 'value': value,
            if (index != null) 'index': index})).timeout(const Duration(seconds: 5));
        if (response.statusCode != 200) throw StateError('HTTP ${response.statusCode}');
        final deadline = Stopwatch()..start();
        final ackUri = Uri.https(
          'lynracontrol-default-rtdb.europe-west1.firebasedatabase.app',
          '/devices/$deviceId/commandAck.json', {'auth': token});
        while (deadline.elapsedMilliseconds < 12000) {
          if (_auth.currentUser?.uid != user.uid) throw StateError('ACCOUNT_CHANGED');
          final remaining = 12000 - deadline.elapsedMilliseconds;
          if (remaining <= 0) break;
          final reply = await http.get(ackUri).timeout(Duration(milliseconds: min(remaining, 3000)));
          if (reply.statusCode != 200) throw StateError('ACK_HTTP ${reply.statusCode}');
          final raw = jsonDecode(reply.body);
          if (raw is Map && raw['id'] == id) {
            if (raw['status'] != 'EXECUTED') throw StateError(raw['status'].toString());
            return;
          }
          await Future<void>.delayed(const Duration(milliseconds: 500));
        }
        throw TimeoutException('ACK_TIMEOUT');
    } finally { _pendingCommands.remove(deviceId); }
  }

}