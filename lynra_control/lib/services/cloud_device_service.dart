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

}