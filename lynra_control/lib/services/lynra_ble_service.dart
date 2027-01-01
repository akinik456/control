import 'dart:io';
import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:flutter/foundation.dart';
import 'package:flutter_blue_plus/flutter_blue_plus.dart';
import 'package:permission_handler/permission_handler.dart';

import '../models/control_program.dart';
import '../models/display_settings.dart';
import '../models/rtc_settings.dart';
import '../models/commissioning_snapshot.dart';
import '../models/analog_device_snapshot.dart';

class LynraBleService extends ChangeNotifier {
  static final LynraBleService instance = LynraBleService._();

  LynraBleService._();

  factory LynraBleService() => instance;
  bool _disposed = false;

  void _update(VoidCallback change) {
    if (_disposed) return;
    change();
    notifyListeners();
  }

  void selectDevice(BluetoothDevice device) {
    _update(() => selectedDevice = device);
    if (scanning) unawaited(_stopScan());
  }

  Future<void> _stopScan() async {
    try {
      await FlutterBluePlus.stopScan();
    } catch (e) {
      debugPrint('BLE stop scan error: $e');
    }
  }

  static const String serviceUuid = '8d21a100-64c2-4c3a-9d1e-123456789abc';
  static const String writeUuid = '8d21a101-64c2-4c3a-9d1e-123456789abc';
  static const String notifyUuid = '8d21a102-64c2-4c3a-9d1e-123456789abc';

  bool scanning = false;
  bool connecting = false;
  bool commandBusy = false;
  bool isConnected = false;
  final List<ScanResult> devices = [];
  BluetoothDevice? selectedDevice;
  BluetoothDevice? connectedDevice;
  BluetoothCharacteristic? connectedRx;
  StreamSubscription<List<int>>? notifySubscription;
  StreamSubscription<BluetoothConnectionState>? connectionSubscription;
  Completer<void>? pendingAck;
  int? pendingSeq;
  int nextSeq = 1;
  int? pendingStatusSeq;
  Completer<int>? pendingStatus;
  String status = 'Disconnected';
  String plcStatus = 'Unknown';
  String? deviceModel;
  int? inputCount;
  int? outputCount;
  (int, int)? get ioCounts {
    final i = inputCount, o = outputCount;
    return isConnected && i != null && o != null ? (i, o) : null;
  }
  String? deviceTarget;
  String? hardwareVersion; // PCB revision, not OTA compatibility.
  String? pcbId;
  int? hardwareProfile;
  int? productionTime;
  List<int>? capabilities;
  bool hardwareReady = false;
  int? firmwareVersionCode;
  String? get firmwareVersion {
    final code = firmwareVersionCode;
    if (code == null) return null;
    return '${(code >> 16) & 255}.${(code >> 8) & 255}.${code & 255}';
  }

  bool? manualMode;
  int? inputMask;
  int? outputMask;
  int? deviceTimeMs;
  int eventCursor = 0;
  int eventCount = 0;
  int eventLossCount = 0;
  final List<({int ms, int inputs, int outputs})> ioEvents = [];
  void _resetEvents() {
    eventCursor = 0; eventCount = 0; eventLossCount = 0; ioEvents.clear();
    actionValues.clear(); actionErrors.clear();
  }
  final actionValues = <(int, int), Map<int, int>>{};
  final actionErrors = <(int, int), String>{};

  Future<void> _pollAction(BluetoothCharacteristic rx, (int, int) key) async {
    final seq = nextSeq++;
    final response = Completer<List<int>>();
    _readSeq = seq;
    _readType = 0x45;
    _readResponse = response;
    try {
      await rx.write(buildFrame(0x44, seq, [key.$1, key.$2]));
      final data = await response.future.timeout(const Duration(milliseconds: 600));
      if (_disposed || !isConnected || connectedRx != rx) return;
      if (data.length < 5 || data[0] != key.$1 || data[1] != key.$2 ||
          data[4] > 22 || data.length != 5 + 9 * data[4]) {
        throw const FormatException('Geçersiz değer paketi');
      }
      final values = <int, int>{};
      final bytes = ByteData.sublistView(Uint8List.fromList(data));
      for (var i = 0; i < data[4]; i++) {
        final offset = 5 + i * 9;
        values[data[offset]] = bytes.getInt64(offset + 1, Endian.little);
      }
      _update(() {
        actionValues.remove(key);
        actionErrors.remove(key);
        if (data[2] == 0) {
          actionValues[key] = values;
        } else {
          actionErrors[key] = data[2] == 2 ? 'Anlık değer yok' : 'Değer alınamadı';
        }
      });
    } catch (_) {
      if (isConnected && connectedRx == rx) _update(() {
        actionValues.remove(key);
        actionErrors[key] = 'Değer alınamadı';
      });
    } finally {
      _readSeq = null;
      _readType = null;
      _readResponse = null;
    }
  }

  int? _readSeq;
  int? _readType;
  Completer<List<int>>? _readResponse;
  int? _ioSeq;
  Completer<void>? _ioResponse;

  Future<void> requestIo({(int, int)? action}) async {
    final rx = connectedRx;
    if (_disposed || !isConnected || connecting || commandBusy ||
        pendingAck != null || rx == null || _ioResponse != null) return;
    final response = Completer<void>();
    final seq = nextSeq++;
    _ioSeq = seq;
    _ioResponse = response;
    try {
      await rx.write(buildFrame(0x32, seq, []));
      await response.future.timeout(const Duration(milliseconds: 600));
      if (!_disposed && isConnected && !connecting && !commandBusy && pendingAck == null) {
        final eventResponse = Completer<void>();
        final eventSeq = nextSeq++;
        _ioSeq = eventSeq;
        _ioResponse = eventResponse;
        try {
          await rx.write(buildFrame(0x34, eventSeq,
            [for (int i=0;i<4;i++) (eventCursor >> (8*i)) & 255]));
          await eventResponse.future.timeout(const Duration(milliseconds: 600));
        } catch (_) { debugPrint('IO EVENTS: timeout/write error; retry cursor=$eventCursor'); }
      }
      if (action != null && !_disposed && isConnected && connectedRx == rx &&
          !connecting && !commandBusy && pendingAck == null) {
        await _pollAction(rx, action);
      }
    } catch (_) {
      _update(() { inputMask = null; outputMask = null; deviceTimeMs = null; manualMode = null; });
    } finally {
      _ioSeq = null;
      _ioResponse = null;
    }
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

  List<int> buildFrame(int type, int seq, List<int> payload) {
    if (payload.length > 65535) {
      throw ArgumentError('Payload too large');
    }
    final frame = List<int>.filled(27 + payload.length, 0);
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
    final crc = calculateCRC32(frame.sublist(2, 23 + payload.length));
    final offset = 23 + payload.length;
    for (int i = 0; i < 4; i++) {
      frame[offset + i] = (crc >> (8 * i)) & 0xFF;
    }
    return frame;
  }

  void handleNotification(List<int> value) {
    if (value.length < 27 ||
        value[0] != 0x4C ||
        value[1] != 0x43 ||
        value[2] != 1 ||
        value[3] != 23) {
      debugPrint('BLE RX: INVALID FRAME');
      return;
    }
    final payloadLength = value[21] | (value[22] << 8);
    if (value.length != 27 + payloadLength) {
      debugPrint('BLE RX: INVALID LENGTH');
      return;
    }
    final receivedCRC = value[value.length - 4] |
        (value[value.length - 3] << 8) |
        (value[value.length - 2] << 16) |
        (value[value.length - 1] << 24);
    final calculatedCRC = calculateCRC32(value.sublist(2, value.length - 4));
    if (receivedCRC != calculatedCRC) {
      debugPrint('BLE RX: CRC ERROR');
      return;
    }
    final type = value[16];
    final seq = value[17] |
        (value[18] << 8) |
        (value[19] << 16) |
        (value[20] << 24);
    if (type == 0x56 ||
    type == 0x41 ||
    type == 0x43 ||
    type == 0x45 ||
    type == 0x61 ||
    type == 0x63 ||
    type == 0x65 ||
    type == 0x67 ||
    type == 0x69 ||
    type == 0x6B ||
    type == 0x6D ||
    type == 0x6F ||
    type == 0x71 ||
    type == 0x77 ||
    type == 0x79 ||
    type == 0x7B ||
    type == 0x7D ||
    type == 0x7F ||
    type == 0x91 ||
    type == 0x93 ||
    type == 0x9A ||
    type == 0xA1 ||
    type == 0xA3 ||
    type == 0xA5 || type == 0xB1 || type == 0xBF) {
      final response = _readResponse;
      if (isConnected && !_disposed && seq == _readSeq && type == _readType &&
          response != null && !response.isCompleted) {
        response.complete(value.sublist(23, 23 + payloadLength));
      }
      return;
    }
    if (type == 0x35) {
      if (seq != _ioSeq || !isConnected || _disposed || payloadLength < 6) return;
      int u32(int o) => value[o] | (value[o+1]<<8) | (value[o+2]<<16) | (value[o+3]<<24);
      final first = u32(23), lost = value[27], count = value[28];
      if (count > 10 || payloadLength != 6 + count*16 || lost > 1) return;
      if (eventCursor != 0 && lost == 0 && first != eventCursor) return;
      _update(() {
        if (lost != 0) { eventLossCount++; ioEvents.clear(); debugPrint('IO EVENTS: BUFFER OVERFLOW'); }
        for (int j=0;j<count;j++) {
          final o = 29+j*16;
          final ms = u32(o) | (u32(o+4)<<32);
          final inputs = u32(o+8), outputs = u32(o+12);
          ioEvents.add((ms: ms, inputs: inputs, outputs: outputs));
          debugPrint('IO EVENT #${(first+j)&0xffffffff} MS=$ms IN=$inputs OUT=$outputs');
        }
        eventCount += count;
        eventCursor = (first+count)&0xffffffff;
        if (ioEvents.length > 2048) ioEvents.removeRange(0, ioEvents.length-2048);
      });
      final response = _ioResponse;
      if (response != null && !response.isCompleted) response.complete();
      return;
    }
    if (type == 0x33) {
      if ((payloadLength != 8 && payloadLength != 16 && payloadLength != 17) || seq != _ioSeq || !isConnected || _disposed) return;
      int readMask(int offset) => value[offset] | (value[offset+1] << 8) |
          (value[offset+2] << 16) | (value[offset+3] << 24);
      _update(() {
        inputMask = readMask(23);
        outputMask = readMask(27);
        manualMode = payloadLength == 17 ? value[39] == 1 : null;
        deviceTimeMs = payloadLength >= 16
            ? readMask(31) | (readMask(35) << 32) : null;
      });
      final response = _ioResponse;
      if (response != null && !response.isCompleted) response.complete();
      return;
    }
    if (type == 0x30) {
      if (payloadLength != 1) {
        debugPrint('BLE RX: INVALID STATUS LENGTH');
        return;
      }
      final state = switch (value[23]) {
        0 => 'STOP',
        1 => 'PROGRAMMING',
        2 => 'RUN',
        3 => 'TEST',
        _ => 'Unknown',
      };
      if (seq == pendingStatusSeq && pendingStatus != null &&
          !pendingStatus!.isCompleted) {
        pendingStatus!.complete(value[23]);
      }
      debugPrint('PLC STATUS: $state');
      if (!_disposed) _update(() => plcStatus = state);
      return;
    }
    if (type == 2) {
      debugPrint('BLE RX: ACK SEQ=$seq CRC=OK');
      if (seq == pendingSeq &&
          pendingAck != null &&
          !pendingAck!.isCompleted) {
        pendingAck!.complete();
      }
    } else {
      debugPrint('BLE RX: TYPE=$type SEQ=$seq CRC=OK');
    }
  }

  Future<bool> sendWithAck(
    BluetoothCharacteristic rx,
    List<int> frame,
    int seq,
  ) async {
    if (pendingAck != null) return false;
    final ack = Completer<void>();
    pendingSeq = seq;
    pendingAck = ack;
    try {
      for (int attempt = 1; attempt <= 3; attempt++) {
        if (ack.isCompleted) return true;
        await rx.write(frame);
        debugPrint('PHONE TX: SEQ=$seq ATTEMPT=$attempt');
        try {
          await ack.future.timeout(
            (frame[16] == 0x10 || frame[16] == 0xBA)
                ? const Duration(seconds: 30)
                : const Duration(seconds: 2),
          );
          debugPrint('ACK CONFIRMED SEQ=$seq');
          return true;
        } on TimeoutException {
          debugPrint('ACK TIMEOUT SEQ=$seq ATTEMPT=$attempt');
        }
      }
      debugPrint('MESSAGE FAILED SEQ=$seq');
      return false;
    } finally {
      pendingAck = null;
      pendingSeq = null;
    }
  }

  Future<void> scan() async {
    if (scanning || connecting || isConnected || commandBusy) return;
    final permissions = await [
      Permission.bluetoothScan,
      Permission.bluetoothConnect,
    ].request();
    if (permissions.values.any((p) => !p.isGranted)) {
      debugPrint('BLE permission denied');
      return;
    }
    if (_disposed) return;
    _update(() {
      scanning = true;
      devices.clear();
      selectedDevice = null;
    });
    final subscription = FlutterBluePlus.scanResults.listen((results) {
      if (_disposed) return;
      _update(() {
        devices
          ..clear()
          ..addAll(results.where((r) =>
              r.advertisementData.advName == 'LynraControl' ||
              r.device.platformName == 'LynraControl'));
      });
    });
    try {
      await FlutterBluePlus.startScan(timeout: const Duration(seconds: 8));
      await FlutterBluePlus.isScanning.where((v) => !v).first;
    } catch (e) {
      debugPrint('BLE scan error: $e');
    } finally {
      await subscription.cancel();
      if (!_disposed) _update(() => scanning = false);
    }
  }

  Future<void> connectOrDisconnect() async {
    if (connecting || commandBusy) return;
    if (isConnected) {
      await disconnect();
    } else {
      final device = selectedDevice;
      if (device != null) await connect(device);
    }
  }

  Future<void> connect(BluetoothDevice device) async {
    if (connecting || isConnected || commandBusy) return;
    _update(() {
      connecting = true;
      firmwareVersionCode = null;
      deviceModel = null;
      inputCount = null;
      outputCount = null;
      deviceTarget = null;
      hardwareVersion = null;
      pcbId = null; hardwareProfile = null; productionTime = null;
      capabilities = null; hardwareReady = false;
      inputMask = null; outputMask = null; deviceTimeMs = null; manualMode = null;
      status = 'Connecting...';
      plcStatus = 'Unknown';
    });
    try {
      if (scanning) await FlutterBluePlus.stopScan();
      await device.connect(
        license: License.free,
        timeout: const Duration(seconds: 10),
      );
      debugPrint('ESP32 CONNECTED');
      if (Platform.isAndroid) {
				final mtu = await device.requestMtu(247);
				debugPrint('BLE MTU: $mtu');
			}
      final services = await device.discoverServices();
			debugPrint('BLE SERVICES: ${services.length}');

for (final s in services) {
  debugPrint('SERVICE: ${s.uuid}');

  for (final c in s.characteristics) {
    debugPrint('  CHARACTERISTIC: ${c.uuid}');
  }
}
      final service = services.firstWhere((s) => s.uuid.toString() == serviceUuid);
      final rx = service.characteristics.firstWhere((c) => c.uuid.toString() == writeUuid);
      final tx = service.characteristics.firstWhere((c) => c.uuid.toString() == notifyUuid);

      await notifySubscription?.cancel();
      notifySubscription = tx.onValueReceived.listen(handleNotification);
      await tx.setNotifyValue(true);
      nextSeq = 1;
      final seq = nextSeq++;
      final helloOk = await sendWithAck(rx, buildFrame(1, seq, []), seq);
      if (!helloOk) throw StateError('HELLO ACK not received');
      // Request the current PLC state after subscribing to notifications.
      final statusSeq = nextSeq++;
      final statusOk = await sendWithAck(
        rx, buildFrame(0x31, statusSeq, []), statusSeq);
      if (!statusOk) debugPrint('PLC STATUS REQUEST FAILED');

      await connectionSubscription?.cancel();
      connectionSubscription = device.connectionState.listen((state) {
        if (state == BluetoothConnectionState.disconnected &&
            connectedDevice?.remoteId == device.remoteId) {
          debugPrint('ESP32 DISCONNECTED');
          connectedDevice = null;
          connectedRx = null;
          firmwareVersionCode = null;
          deviceModel = null;
          inputCount = null;
          outputCount = null;
          deviceTarget = null;
          hardwareVersion = null;
      pcbId = null; hardwareProfile = null; productionTime = null;
      capabilities = null; hardwareReady = false;
          inputMask = null; outputMask = null; deviceTimeMs = null; manualMode = null;
          _resetEvents();
          isConnected = false;
          pendingAck = null;
          pendingSeq = null;
          if (!_disposed) _update(() {
            status = 'Disconnected';
            plcStatus = 'Unknown';
          });
        }
      });

      if (_disposed) {
        await notifySubscription?.cancel();
        await connectionSubscription?.cancel();
        await device.disconnect();
        return;
      }
      _update(() {
        connectedDevice = device;
        connectedRx = rx;
        isConnected = true;
        commandBusy = true;
        status = 'Connected';
      });
      // Query once during connection setup, before normal polling starts.
      try {
        final data = await _requestProgramPacket(rx, 0x70, []);
        if (data.length != 4 || data[3] != 0) {
          throw const FormatException('Invalid firmware version response');
        }
        final code = ByteData.sublistView(Uint8List.fromList(data))
            .getUint32(0, Endian.little);
        if (!_disposed && isConnected && connectedRx == rx) {
          _update(() => firmwareVersionCode = code);
          debugPrint('FW VERSION: $firmwareVersion (CODE=$code)');
        }
      } catch (e) {
        // Older firmware may not support this query. Keep BLE usable.
        debugPrint('FW VERSION: unavailable ($e)');
      }
      try {
        final data = await _requestProgramPacket(rx, 0x76, []);
        if (data.length < 3 || (data[0] != 1 && data[0] != 2) ||
            data[1] != 1 || data[2] != 0) {
          throw const FormatException('Invalid hardware info header');
        }
        final raw = ByteData.sublistView(Uint8List.fromList(data));
        final fields = <int, List<int>>{};
        var offset = 3;
        while (offset < data.length) {
          if (data.length - offset < 4) throw const FormatException('Truncated TLV');
          final type = raw.getUint16(offset, Endian.little);
          final length = raw.getUint16(offset + 2, Endian.little);
          offset += 4;
          if (length > data.length - offset || fields.containsKey(type)) {
            throw const FormatException('Invalid TLV');
          }
          fields[type] = data.sublist(offset, offset + length);
          offset += length;
        }
        int byteField(int type, int max) {
          final v = fields[type];
          if (v == null || v.length != 1 || v.first > max) {
            throw const FormatException('Invalid capability');
          }
          return v.first;
        }
        int uintField(int type) {
          final v = fields[type];
          if (v == null || v.length != 4) throw const FormatException('Invalid uint32 field');
          return ByteData.sublistView(Uint8List.fromList(v)).getUint32(0, Endian.little);
        }
        String textField(int type, int max) {
          final v = fields[type];
          if (v == null || v.isEmpty || v.length > max) throw const FormatException('Invalid identity field');
          final text = ascii.decode(v);
          if (!RegExp(r'^[A-Za-z0-9_.-]+$').hasMatch(text)) throw const FormatException('Invalid identity text');
          return text;
        }
        final ready = byteField(0x105, 1) == 1;
        final target = data[0] == 1 ? 'ESP32' : 'ESP32-S3';
        if (!ready) throw StateError('Hardware not activated or unsupported');
        final caps = List<int>.generate(9, (i) => byteField(i + 1, i < 2 ? 32 : i >= 6 ? 1 : 255));
        final model = textField(0x100, 64);
        final pcb = textField(0x101, 32);
        final revision = textField(0x102, 16);
        final profile = uintField(0x103);
        final time = uintField(0x104);
        if (profile == 0) throw const FormatException('Invalid hardware profile');
        if (!_disposed && isConnected && connectedRx == rx) {
          _update(() {
            deviceModel = model;
            inputCount = caps[0];
            outputCount = caps[1];
            deviceTarget = target;
            hardwareVersion = revision;
            pcbId = pcb;
            hardwareProfile = profile;
            productionTime = time;
            capabilities = List<int>.unmodifiable(caps);
            hardwareReady = true;
          });
          debugPrint('HW INFO: MODEL=$model TARGET=$target PCB=$pcb REV=$revision PROFILE=$profile DI=${caps[0]} DO=${caps[1]}');
        }
      } catch (e) {
        debugPrint('HW INFO: unavailable ($e)');
      } finally {
        _update(() => commandBusy = false);
      }
    } catch (e) {
      debugPrint('BLE connection error: $e');
      try {
				debugPrint('BLE DISCONNECT REQUEST');
				await device.disconnect();
				debugPrint('BLE DISCONNECT SUCCESS');
			} catch (e) {
				debugPrint('BLE DISCONNECT ERROR: $e');
			}
      if (!_disposed) {
        _update(() {
          connectedDevice = null;
          connectedRx = null;
          firmwareVersionCode = null;
          deviceModel = null;
          inputCount = null;
          outputCount = null;
          deviceTarget = null;
          hardwareVersion = null;
      pcbId = null; hardwareProfile = null; productionTime = null;
      capabilities = null; hardwareReady = false;
          inputMask = null; outputMask = null; deviceTimeMs = null; manualMode = null;
          _resetEvents();
          isConnected = false;
          status = 'Connection failed';
          plcStatus = 'Unknown';
        });
      }
    } finally {
      if (!_disposed) _update(() => connecting = false);
    }
  }

  Future<void> disconnect() async {
    final device = connectedDevice;
    if (device == null || connecting || commandBusy) return;
    _update(() => connecting = true);
    try {
      await device.disconnect();
    } catch (e) {
      debugPrint('BLE disconnect error: $e');
    } finally {
      await notifySubscription?.cancel();
      notifySubscription = null;
      await connectionSubscription?.cancel();
      connectionSubscription = null;
      connectedDevice = null;
      connectedRx = null;
      firmwareVersionCode = null;
      deviceModel = null;
      inputCount = null;
      outputCount = null;
      deviceTarget = null;
      hardwareVersion = null;
      pcbId = null; hardwareProfile = null; productionTime = null;
      capabilities = null; hardwareReady = false;
      inputMask = null; outputMask = null; deviceTimeMs = null; manualMode = null;
      _resetEvents();
      isConnected = false;
      pendingAck = null;
      pendingSeq = null;
      if (!_disposed) {
        _update(() {
          connecting = false;
          status = 'Disconnected';
          plcStatus = 'Unknown';
        });
      }
    }
  }

  Future<void> setManualMode(bool enabled) =>
      _sendInputCommand(0x36, [enabled ? 1 : 0]);

  Future<void> setManualInput(int index, bool on) async {
    if (index < 0 || index >= (inputCount ?? 0) || manualMode != true) return;
    await _sendInputCommand(0x37, [index, on ? 1 : 0]);
  }

  Future<void> setManualOutput(int index, bool on) async {
    if (index < 0 || index >= (outputCount ?? 0) || manualMode != true) return;
    await _sendInputCommand(0x39, [index, on ? 1 : 0]);
  }

  Future<void> _sendInputCommand(int type, List<int> payload) async {
    final rx = connectedRx;
    if (_disposed || !isConnected || rx == null || connecting ||
        commandBusy || pendingAck != null || manualMode == null) return;
    _update(() => commandBusy = true);
    try {
      // Let the outstanding polling write finish before sending a command.
      while (_ioResponse != null && isConnected && !_disposed) {
        await Future<void>.delayed(const Duration(milliseconds: 10));
      }
      if (_disposed || !isConnected || connectedRx != rx) return;
      final seq = nextSeq++;
      final ok = await sendWithAck(rx, buildFrame(type, seq, payload), seq);
      debugPrint('INPUT COMMAND: ${ok ? "ACK" : "FAILED"}');
    } catch (e) {
      debugPrint('INPUT COMMAND ERROR: $e');
    } finally {
      if (!_disposed) {
        _update(() { commandBusy = false; manualMode = null; });
        await requestIo();
      }
    }
  }

  Future<void> restartDevice() async {
    final rx = connectedRx;
    if (_disposed || !isConnected || rx == null || connecting ||
        commandBusy || pendingAck != null) return;
    _update(() => commandBusy = true);
    try {
      while (_ioResponse != null && isConnected && !_disposed) {
        await Future<void>.delayed(const Duration(milliseconds: 10));
      }
      if (_disposed || !isConnected || connectedRx != rx) return;
      final seq = nextSeq++;
      final ok = await sendWithAck(rx, buildFrame(0x38, seq, []), seq);
      debugPrint('RESET: ${ok ? "ACK" : "RESULT UNKNOWN"}');
      if (ok) await Future<void>.delayed(const Duration(milliseconds: 800));
    } catch (e) {
      debugPrint('RESET: RESULT UNKNOWN: $e');
    } finally {
      if (!_disposed) _update(() => commandBusy = false);
    }
  }

  Future<void> sendPlcCommand(int type) async {
    final rx = connectedRx;
    if (!isConnected || rx == null || commandBusy || pendingAck != null) return;
    _update(() => commandBusy = true);
    try {
      while (_ioResponse != null && isConnected && !_disposed) {
        await Future<void>.delayed(const Duration(milliseconds: 10));
      }
      if (_disposed || !isConnected || connectedRx != rx) return;
      final seq = nextSeq++;
      final ok = await sendWithAck(rx, buildFrame(type, seq, []), seq);
      debugPrint('PLC ${type == 0x20 ? 'RUN' : 'STOP'}: ${ok ? 'ACK' : 'FAILED'}');
    } catch (e) {
      debugPrint('PLC COMMAND ERROR: $e');
    } finally {
      if (!_disposed) _update(() => commandBusy = false);
    }
  }

  Future<List<int>> _requestProgramPacket(BluetoothCharacteristic rx,
      int type, List<int> payload) async {
    for (var attempt = 0; attempt < 3; attempt++) {
      if (_disposed || !isConnected || connectedRx != rx) {
        throw StateError('BLE bağlantısı kesildi.');
      }
      final seq = nextSeq++;
      final response = Completer<List<int>>();
      _readSeq = seq;
      _readType = type + 1;
      _readResponse = response;
      try {
        await rx.write(buildFrame(type, seq, payload));
        return await response.future.timeout(
          type == 0x40
              ? const Duration(seconds: 30)
              : const Duration(seconds: 2),
        );
      } on TimeoutException {
        debugPrint('PROGRAM READ TIMEOUT: $seq');
      } finally {
        _readSeq = null;
        _readType = null;
        _readResponse = null;
      }
    }
    throw StateError('Program okuma zaman aşımı.');
  }
	Future<List<int>> _requestWifiPacket(
  int type,
  List<int> payload,
) async {
  final rx = connectedRx;

  if (_disposed || !isConnected || rx == null ||
      connecting || commandBusy || pendingAck != null) {
    throw StateError('Cihaz hazır değil.');
  }

  _update(() => commandBusy = true);

  try {
    while (_ioResponse != null && isConnected && !_disposed) {
      await Future<void>.delayed(
        const Duration(milliseconds: 10),
      );
    }

    final data = await _requestProgramPacket(
      rx, type, payload,
    );

    if (_disposed || !isConnected || connectedRx != rx) {
      throw StateError('BLE bağlantısı kesildi.');
    }

    return data;
  } finally {
    _update(() => commandBusy = false);
  }
}
Future<String> readDeviceId() async {
  final data = await _requestWifiPacket(0x62, []);

  if (data.length != 6) {
    throw const FormatException('Geçersiz cihaz kimliği.');
  }

  return data
      .map((b) => b.toRadixString(16).padLeft(2, '0'))
      .join()
      .toUpperCase();
}

Future<bool> readWifiLicense() async {
  final data = await _requestWifiPacket(0x64, []);

  if (data.length != 1 || data[0] > 1) {
    throw const FormatException('Geçersiz lisans durumu.');
  }

  return data[0] == 1;
}
Future<bool> activateWifiLicense(String code) async {
  code = code.trim();

  if (!RegExp(r'^[A-Za-z0-9_-]{86}$').hasMatch(code)) {
    throw const FormatException('Geçersiz aktivasyon kodu.');
  }

  final data = await _requestWifiPacket(
    0x66,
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

  final data = await _requestWifiPacket(
    0x68,
    payload,
  );

  if (data.length != 1 || data[0] > 1) {
    throw const FormatException(
      'Geçersiz Wi-Fi yapılandırma cevabı.',
    );
  }

  return data[0] == 1;
}
Future<bool> readRs232Events() async {
  final data = await _requestWifiPacket(0x6C, []);
  if (data.length != 1 || data[0] > 1) {
    throw const FormatException('Invalid RS232 event setting.');
  }
  return data[0] == 1;
}

Future<bool> setRs232Events(bool enabled) async {
  final data = await _requestWifiPacket(0x6E, [enabled ? 1 : 0]);
  if (data.length != 1 || data[0] > 1) {
    throw const FormatException('Invalid RS232 event response.');
  }
  return data[0] == 1;
}

  // Device commissioning is independent of the remote/manual path.
  Future<T> _withCommissioning<T>(
      Future<T> Function(BluetoothCharacteristic rx) operation) async {
    final rx = connectedRx;
    if (_disposed || !isConnected || !hardwareReady || rx == null ||
        connecting || commandBusy || pendingAck != null) {
      throw StateError('Cihaz hazır değil.');
    }
    _update(() => commandBusy = true);
    try {
      while (_ioResponse != null || _readResponse != null) {
        _checkCommissioningLink(rx);
        await Future<void>.delayed(const Duration(milliseconds: 10));
      }
      _checkCommissioningLink(rx);
      if ((connectedDevice?.mtuNow ?? 23) < 61) {
        throw StateError('BLE MTU < 61');
      }
      return await operation(rx);
    } finally {
      _update(() => commandBusy = false);
    }
  }

  void _checkCommissioningLink(BluetoothCharacteristic rx) {
    if (_disposed || !isConnected || !identical(connectedRx, rx)) {
      throw StateError('BLE bağlantısı kesildi.');
    }
  }

  Future<CommissioningSnapshot> _commissioningRequest(
      BluetoothCharacteristic rx, int cmd, List<int> payload) async {
    _checkCommissioningLink(rx);
    final seq = nextSeq++;
    final response = Completer<List<int>>();
    _readSeq = seq;
    _readType = 0xB1;
    _readResponse = response;
    try {
      await rx.write(buildFrame(cmd, seq, payload))
          .timeout(const Duration(seconds: 3));
      final data = await response.future.timeout(const Duration(seconds: 3));
      _checkCommissioningLink(rx);
      final result = CommissioningSnapshot.decode(data);
      if (result.mode != CommissioningMode.idle) {
        _update(() => plcStatus = 'TEST');
      }
      return result;
    } finally {
      _readSeq = null;
      _readType = null;
      _readResponse = null;
    }
  }

  Future<int> _commissioningStatus(BluetoothCharacteristic rx, int cmd) async {
    _checkCommissioningLink(rx);
    final seq = nextSeq++;
    final response = Completer<int>();
    pendingStatusSeq = seq;
    pendingStatus = response;
    try {
      await rx.write(buildFrame(cmd, seq, []))
          .timeout(const Duration(seconds: 3));
      final result = await response.future.timeout(const Duration(seconds: 3));
      _checkCommissioningLink(rx);
      return result;
    } finally {
      pendingStatusSeq = null;
      pendingStatus = null;
    }
  }

  Future<CommissioningSnapshot> readCommissioning({bool status = false}) =>
      _withCommissioning((rx) async {
        final result = await _commissioningRequest(rx, 0xB0, []);
        if (status) await _commissioningStatus(rx, 0x31);
        return result;
      });

  Future<void> stopForCommissioning() => _withCommissioning((rx) async {
    if (await _commissioningStatus(rx, 0x21) != 0) {
      throw StateError('STOP doğrulanamadı.');
    }
  });

  Future<CommissioningSnapshot> beginCommissioning(CommissioningMode mode) =>
      _withCommissioning((rx) async {
        if (mode == CommissioningMode.idle || plcStatus != 'STOP') {
          throw StateError('Önce STOP.');
        }
        final result = await _commissioningRequest(rx, 0xB2, [mode.index]);
        if (result.mode != mode || result.physicalOutputs != 0 ||
            result.forceMask != 0) {
          throw StateError('Test başlangıcı doğrulanamadı.');
        }
        return result;
      });

  Future<CommissioningSnapshot> setCommissioningInput(int index, int source) =>
      _withCommissioning((rx) =>
        _commissioningRequest(rx, 0xB4, [index, source]));

  Future<CommissioningSnapshot> setCommissioningOutput(int index, bool on) =>
      _withCommissioning((rx) =>
        _commissioningRequest(rx, 0xB6, [index, on ? 1 : 0]));

  Future<AnalogDeviceSnapshot> _analogRequest(BluetoothCharacteristic rx) async {
    _checkCommissioningLink(rx);
    if ((connectedDevice?.mtuNow ?? 23) < 111) {
      throw StateError('Analog BLE MTU < 111');
    }
    final seq = nextSeq++;
    final response = Completer<List<int>>();
    _readSeq = seq;
    _readType = 0xBF;
    _readResponse = response;
    try {
      await rx.write(buildFrame(0xBE, seq, [])).timeout(const Duration(seconds: 2));
      final data = await response.future.timeout(const Duration(seconds: 2));
      _checkCommissioningLink(rx);
      return AnalogDeviceSnapshot.decode(data);
    } finally {
      _readSeq = null;
      _readType = null;
      _readResponse = null;
    }
  }

  Future<AnalogDeviceSnapshot> readAnalogSnapshot() => _withCommissioning(_analogRequest);

  Future<CommissioningSnapshot> setCommissioningAnalogRaw(bool valid, int raw) =>
      _withCommissioning((rx) {
        if (raw < -2147483648 || raw > 2147483647) {
          throw const FormatException('Analog ham değer sınır dışında.');
        }
        return _commissioningRequest(rx, 0xBC,
          [valid ? 1 : 0, for (var i = 0; i < 4; i++) (raw >> (8*i)) & 255]);
      });

  Future<CommissioningSnapshot> endCommissioning() =>
      _withCommissioning((rx) async {
        // B8 is only accepted for an active session. If already expired,
        // B0 confirms idle; the separate STOP status confirms termination.
        final before = await _commissioningRequest(rx, 0xB0, []);
        final result = before.mode == CommissioningMode.idle ? before :
            await _commissioningRequest(rx, 0xB8, []);
        if (result.mode != CommissioningMode.idle ||
            (before.mode != CommissioningMode.idle && !result.hold) ||
            result.physicalOutputs != 0 ||
            await _commissioningStatus(rx, 0x31) != 0) {
          throw StateError('Test sonu doğrulanamadı.');
        }
        return result;
      });

  // RTC v1 shares the existing exclusive BLE response slot.
  bool get supportsRtcSettings => isConnected && hardwareReady;

  void _checkRtcLink(BluetoothCharacteristic rx) {
    if (_disposed || !supportsRtcSettings || !identical(connectedRx, rx)) {
      throw StateError('RTC BLE disconnected');
    }
  }

  Future<T> _withRtc<T>(
      Future<T> Function(BluetoothCharacteristic rx) operation) async {
    final rx = connectedRx;
    if (_disposed || !supportsRtcSettings || rx == null ||
        connecting || commandBusy || pendingAck != null) {
      throw StateError('RTC BLE device not ready');
    }
    _update(() => commandBusy = true);
    try {
      while (_ioResponse != null) {
        _checkRtcLink(rx);
        await Future<void>.delayed(const Duration(milliseconds: 10));
      }
      _checkRtcLink(rx);
      // 27 byte Lynra frame + 44 byte RTC reply + 3 byte ATT header.
      if ((connectedDevice?.mtuNow ?? 23) < 74) {
        throw StateError('RTC ATT MTU < 74');
      }
      return await operation(rx);
    } finally {
      _update(() => commandBusy = false);
    }
  }

  Future<RtcSnapshot> _rtcRequest(BluetoothCharacteristic rx,
      int command, List<int> payload) async {
    _checkRtcLink(rx);
    final seq = nextSeq++;
    final response = Completer<List<int>>();
    _readSeq = seq;
    _readType = command + 1;
    _readResponse = response;
    try {
      // Never blindly retransmit a clock or NVS write after a lost reply.
      await rx.write(buildFrame(command, seq, payload));
      final bytes = await response.future.timeout(const Duration(seconds: 4));
      _checkRtcLink(rx);
      return RtcSnapshot.decode(bytes);
    } finally {
      _readSeq = null;
      _readType = null;
      _readResponse = null;
    }
  }

  Future<RtcSnapshot> readRtcSettings() =>
      _withRtc((rx) => _rtcRequest(rx, 0xA0, []));

  void _requireRtcStop() {
    if (plcStatus != 'STOP' || manualMode != false) {
      throw const RtcProtocolException(2);
    }
  }

  // One explicit user action sets location, local offset and time. The
  // firmware v1 uses two separate write commands; hold the BLE gate throughout.
  Future<RtcSnapshot> syncRtcFromHost({
    required RtcConfig original,
    required double latitude,
    required double longitude,
    required Object? connection,
  }) => _withRtc((rx) async {
    if (!identical(connection, rx)) throw StateError('RTC BLE disconnected');
    _requireRtcStop();
    if (!latitude.isFinite || !longitude.isFinite ||
        latitude.abs() > 90 || longitude.abs() > 180) {
      throw const FormatException('RTC location range');
    }
    final fresh = await _rtcRequest(rx, 0xA0, []);
    if (!fresh.config.sameAs(original)) {
      throw StateError('RTC CONFLICT');
    }

    final desired = RtcConfig(
      offsetMinutes: DateTime.now().timeZoneOffset.inMinutes,
      latitudeE6: (latitude * 1000000).round(),
      longitudeE6: (longitude * 1000000).round(),
      locationValid: true,
    );
    final configPayload = desired.toPayload();
    _requireRtcStop();
    // Avoid unnecessary flash writes if nothing changed.
    if (!fresh.config.sameAs(desired)) {
      await _rtcRequest(rx, 0xA2, configPayload);
    }
    _requireRtcStop();
    final utc = DateTime.now().toUtc().millisecondsSinceEpoch ~/ 1000;
    await _rtcRequest(rx, 0xA4, RtcSnapshot.utcPayload(utc));

    final actual = await _rtcRequest(rx, 0xA0, []);
    final now = DateTime.now().toUtc().millisecondsSinceEpoch ~/ 1000;
    if (!actual.config.sameAs(desired) || !actual.clockValid ||
        (actual.utcSeconds - now).abs() > 5) {
      throw StateError('RTC SYNC READBACK');
    }
    return actual;
  });

  // TFT V1: use the same pending-response slot and exclusive command gate
  // as program/OTA/I/O. Retries intentionally keep the same sequence number.
  bool get supportsDisplaySettings =>
      isConnected && hardwareReady && deviceTarget == 'ESP32';

  void _checkDisplayLink(BluetoothCharacteristic rx) {
    if (_disposed || !supportsDisplaySettings || !identical(connectedRx, rx)) {
      throw StateError('TFT BLE disconnected');
    }
  }

  Future<T> _withDisplay<T>(
      Future<T> Function(BluetoothCharacteristic rx, int chunk) operation) async {
    final rx = connectedRx;
    if (_disposed || !supportsDisplaySettings || rx == null ||
        connecting || commandBusy || pendingAck != null) {
      throw StateError('TFT BLE device not ready');
    }
    _update(() => commandBusy = true);
    try {
      while (_ioResponse != null) {
        _checkDisplayLink(rx);
        await Future<void>.delayed(const Duration(milliseconds: 10));
      }
      _checkDisplayLink(rx);
      final mtu = connectedDevice?.mtuNow ?? 23;
      if (mtu < 46) throw StateError('TFT requires ATT MTU >= 46 (MTU=$mtu)');
      final chunk = (mtu - 37).clamp(1, 192).toInt();
      return await operation(rx, chunk);
    } finally {
      _update(() => commandBusy = false);
    }
  }

  Future<List<int>> _displayRequest(BluetoothCharacteristic rx,
      int command, int reply, int seq, List<int> payload) async {
    final response = Completer<List<int>>();
    _readSeq = seq;
    _readType = reply;
    _readResponse = response;
    try {
      final frame = buildFrame(command, seq, payload);
      for (var attempt = 0; attempt < 3; attempt++) {
        _checkDisplayLink(rx);
        if (!response.isCompleted) await rx.write(frame);
        try {
          final data = await response.future.timeout(const Duration(seconds: 3));
          _checkDisplayLink(rx);
          return data;
        } on TimeoutException {
          debugPrint('TFT TIMEOUT: CMD=$command SEQ=$seq');
        }
      }
      throw TimeoutException('TFT command 0x${command.toRadixString(16)}');
    } finally {
      _readSeq = null;
      _readType = null;
      _readResponse = null;
    }
  }

  int _tftU16(List<int> p, int o) => p[o] | (p[o+1] << 8);
  int _tftU32(List<int> p, int o) =>
      p[o] | (p[o+1] << 8) | (p[o+2] << 16) | (p[o+3] << 24);
  List<int> _tftLe(int value, int size) =>
      [for (var i = 0; i < size; i++) (value >> (8*i)) & 255];

  void _tftStatus(int status) {
    const reasons = ['OK', 'INVALID', 'BUSY', 'NO_SESSION', 'CONFLICT',
      'OFFSET', 'CRC', 'STORAGE'];
    if (status != 0) {
      throw StateError('TFT: ${status < reasons.length ? reasons[status] : status}');
    }
  }

  Future<DisplaySettings> _readDisplayLocked(
      BluetoothCharacteristic rx, int chunk) async {
    final seq = nextSeq++;
    final info = await _displayRequest(rx, 0x90, 0x91, seq, []);
    if (info.length != 16) throw const FormatException('TFT INFO');
    _tftStatus(info[0]);
    final size = _tftU16(info, 2);
    final crc = _tftU32(info, 4);
    final revision = _tftU32(info, 8);
    final token = _tftU32(info, 12);
    if (info[1] != 1 || size != DisplaySettings.recordSize || token != seq) {
      throw const FormatException('TFT record version, size or token');
    }
    final bytes = <int>[];
    while (bytes.length < size) {
      final offset = bytes.length;
      final count = (size - offset).clamp(1, chunk).toInt();
      final data = await _displayRequest(rx, 0x92, 0x93, nextSeq++,
          [..._tftLe(token, 4), ..._tftLe(offset, 2), count]);
      if (data.length < 7) throw const FormatException('TFT DATA');
      _tftStatus(data[0]);
      if (_tftU32(data, 1) != token || _tftU16(data, 5) != offset ||
          data.length != 7 + count) {
        throw const FormatException('TFT DATA offset/token/length');
      }
      bytes.addAll(data.sublist(7));
    }
    if (calculateCRC32(bytes) != crc) throw const FormatException('TFT record CRC');
    return DisplaySettings(bytes, revision);
  }

  Future<DisplaySettings> readDisplaySettings() =>
      _withDisplay(_readDisplayLocked);

  (int, int) _tftWriteReply(List<int> p, int command, int token) {
    if (p.length != 12 || p[0] != command) {
      throw const FormatException('TFT WRITE reply');
    }
    _tftStatus(p[1]);
    if (_tftU32(p, 2) != token) throw const FormatException('TFT transaction ID');
    return (_tftU16(p, 6), _tftU32(p, 8));
  }

  Future<DisplaySettings> saveDisplaySettings(
      DisplaySettings original, DisplaySettings desired) =>
      _withDisplay((rx, chunk) async {
    // Verify that the editing snapshot is still current, including after
    // a device reboot (RAM revision alone is not globally unique).
    final fresh = await _readDisplayLocked(rx, chunk);
    if (fresh.revision != original.revision ||
        !listEquals(fresh.bytes, original.bytes)) {
      throw StateError('TFT: CONFLICT');
    }
    final bytes = desired.bytes;
    final token = nextSeq++;
    bool committed = false;
    try {
      final begin = await _displayRequest(rx, 0x94, 0x9a, token, [
        ..._tftLe(fresh.revision, 4), ..._tftLe(bytes.length, 2),
        ..._tftLe(calculateCRC32(bytes), 4),
      ]);
      final beginReply = _tftWriteReply(begin, 0x94, token);
      if (beginReply.$1 != 0 || beginReply.$2 != fresh.revision) {
        throw const FormatException('TFT BEGIN reply');
      }
      var offset = 0;
      while (offset < bytes.length) {
        final count = (bytes.length - offset).clamp(1, chunk).toInt();
        final data = await _displayRequest(rx, 0x96, 0x9a, nextSeq++, [
          ..._tftLe(token, 4), ..._tftLe(offset, 2),
          ...bytes.sublist(offset, offset + count),
        ]);
        final ack = _tftWriteReply(data, 0x96, token);
        if (ack.$1 != offset + count || ack.$2 != fresh.revision) {
          throw const FormatException('TFT WRITE offset');
        }
        offset += count;
      }
      final end = await _displayRequest(
          rx, 0x98, 0x9a, nextSeq++, _tftLe(token, 4));
      final ack = _tftWriteReply(end, 0x98, token);
      if (ack.$1 != bytes.length) throw const FormatException('TFT END length');
      committed = true;
      final actual = await _readDisplayLocked(rx, chunk);
      if (!listEquals(bytes, actual.bytes) || actual.revision != ack.$2) {
        throw StateError('TFT write verification failed');
      }
      return actual;
    } catch (_) {
      if (!committed && isConnected && identical(connectedRx, rx)) {
        try {
          await _displayRequest(rx, 0x9c, 0x9a, nextSeq++, _tftLe(token, 4));
        } catch (_) {
          // Firmware clears any incomplete transaction on disconnect/timeout.
        }
      }
      rethrow;
    }
  });

  Future<List<int>> readIoSettings() async {
    final data = await _requestWifiPacket(0x78, []);
    return _decodeIoSettings(data);
  }

  List<int> _decodeIoSettings(List<int> data) {
    if (data.length != 16) {
      throw const FormatException('Invalid I/O settings response');
    }
    final bytes = ByteData.sublistView(Uint8List.fromList(data));
    return List<int>.generate(4, (i) => bytes.getUint32(i * 4, Endian.little));
  }

  Future<void> saveIoSettings(List<int> masks) async {
    if (masks.length != 4 || masks.any((m) => m < 0 || m > 0xffffffff) ||
        (masks[0] & masks[2]) != 0 || (masks[1] & masks[3]) != 0) {
      throw const FormatException('Invalid I/O settings');
    }
    final expected = List<int>.of(masks);
    final rx = connectedRx;
    if (_disposed || !isConnected || rx == null || connecting ||
        commandBusy || pendingAck != null) {
      throw StateError('BLE device not ready');
    }
    _update(() => commandBusy = true);
    void check() {
      if (_disposed || !isConnected || connectedRx != rx) {
        throw StateError('BLE disconnected');
      }
    }
    try {
      while (_ioResponse != null) {
        check();
        await Future<void>.delayed(const Duration(milliseconds: 10));
      }
      check();
      final payload = <int>[
        for (final mask in expected)
          for (int i = 0; i < 4; i++) (mask >> (8 * i)) & 255,
      ];
      final result = await _requestProgramPacket(rx, 0x7A, payload);
      check();
      if (result.length != 1 || result[0] != 1) {
        throw StateError('I/O settings write rejected');
      }
      final actual = _decodeIoSettings(await _requestProgramPacket(rx, 0x78, []));
      check();
      if (!listEquals(expected, actual)) {
        throw StateError('I/O settings verification failed');
      }
    } finally {
      _update(() => commandBusy = false);
    }
  }

  static const modbusBaudRates = [9600, 19200, 38400, 57600, 115200];

  bool _validModbusSettings(List<int> s) => s.length == 4 &&
      s[0] >= 1 && s[0] <= 247 && modbusBaudRates.contains(s[1]) &&
      s[2] >= 0 && s[2] <= 2 && (s[3] == 1 || s[3] == 2);

  List<int> _decodeModbusSettings(List<int> data) {
    if (data.length != 7) throw const FormatException('Invalid Modbus response');
    final bytes = ByteData.sublistView(Uint8List.fromList(data));
    final settings = [data[0], bytes.getUint32(1, Endian.little), data[5], data[6]];
    if (!_validModbusSettings(settings)) throw const FormatException('Invalid Modbus settings');
    return settings;
  }

  Future<List<int>> readModbusSettings() async =>
      _decodeModbusSettings(await _requestWifiPacket(0x7C, []));

  Future<void> saveModbusSettings(List<int> settings) async {
    if (!_validModbusSettings(settings)) {
      throw const FormatException('Invalid Modbus settings');
    }
    final expected = List<int>.of(settings);
    final rx = connectedRx;
    if (_disposed || !isConnected || rx == null || connecting ||
        commandBusy || pendingAck != null) {
      throw StateError('BLE device not ready');
    }
    _update(() => commandBusy = true);
    void check() {
      if (_disposed || !isConnected || connectedRx != rx) {
        throw StateError('BLE disconnected');
      }
    }
    try {
      while (_ioResponse != null) {
        check();
        await Future<void>.delayed(const Duration(milliseconds: 10));
      }
      check();
      final payload = <int>[
        expected[0],
        for (int i = 0; i < 4; i++) (expected[1] >> (8 * i)) & 255,
        expected[2], expected[3],
      ];
      final result = await _requestProgramPacket(rx, 0x7E, payload);
      check();
      if (result.length != 1 || result[0] != 1) {
        throw StateError('Modbus settings write rejected');
      }
      final actual = _decodeModbusSettings(await _requestProgramPacket(rx, 0x7C, []));
      check();
      if (!listEquals(expected, actual)) {
        throw StateError('Modbus settings verification failed');
      }
    } finally {
      _update(() => commandBusy = false);
    }
  }

Future<int> readWifiState() async {
  final data = await _requestWifiPacket(0x6A, []);

  if (data.length != 1 || data[0] > 6) {
    throw const FormatException(
      'Geçersiz Wi-Fi durumu.',
    );
  }

  return data[0];
}
	Future<String> readPairingCode() async {
  final rx = connectedRx;

  if (_disposed || !isConnected || rx == null ||
      connecting || commandBusy || pendingAck != null) {
    throw StateError('Cihaz hazır değil.');
  }

  _update(() => commandBusy = true);

  try {
    while (_ioResponse != null && isConnected && !_disposed) {
      await Future<void>.delayed(
        const Duration(milliseconds: 10),
      );
    }

    final data = await _requestProgramPacket(rx, 0x60, []);

    if (_disposed || !isConnected || connectedRx != rx) {
      throw StateError('BLE bağlantısı kesildi.');
    }

    final code = String.fromCharCodes(data);

    if (code.length != 19 ||
        !RegExp(r'^[A-HJ-NP-Z2-9]{4}(-[A-HJ-NP-Z2-9]{4}){3}$')
            .hasMatch(code)) {
      throw const FormatException('Pairing code geçersiz.');
    }

    debugPrint('PAIRING CODE READ OK');

    return code;
  } finally {
    _update(() => commandBusy = false);
  }
}
  // Signed OTA transport. The caller must verify the downloaded SHA-256
  // and obtain explicit user confirmation before calling this method.
  Future<void> transferFirmware({
    required String expectedDeviceId,
    required Uint8List image,
    required Uint8List manifest,
    required void Function(int sent, int total) onProgress,
    bool Function()? isCancelled,
  }) async {
    final rx = connectedRx;
    if (_disposed || !isConnected || connecting || commandBusy ||
        pendingAck != null || rx == null) {
      throw StateError('BLE device not ready');
    }
    final bytes = Uint8List.fromList(image);
    final signed = Uint8List.fromList(manifest);
    if (signed.length != 170 || bytes.isEmpty) {
      throw const FormatException('Invalid firmware manifest');
    }
    final header = ByteData.sublistView(signed);
    final version = header.getUint32(4, Endian.little);
    final count = signed[9];
    if (count < 1 || count > 16) throw const FormatException('Invalid profile count');
    final profiles = <int>[];
    for (var i = 0; i < 16; i++) {
      final id = header.getUint32(10 + 4*i, Endian.little);
      if (i < count) {
        if (id <= (profiles.isEmpty ? 0 : profiles.last)) throw const FormatException('Invalid profile list');
        profiles.add(id);
      } else if (id != 0) {
        throw const FormatException('Invalid profile padding');
      }
    }
    final target = switch (signed[8]) { 1 => 'ESP32', 2 => 'ESP32-S3', _ => null };
    final current = firmwareVersionCode;
    if (header.getUint32(0, Endian.little) != bytes.length ||
        current == null || version <= current || version > 0xffffff ||
        target == null || target != deviceTarget || !profiles.contains(hardwareProfile) ||
        !RegExp(r'^[A-F0-9]{12}$').hasMatch(expectedDeviceId)) {
      throw StateError('Firmware/device mismatch');
    }
    _update(() => commandBusy = true);
    bool beginAttempted = false;
    bool endAttempted = false;
    void check() {
      if (_disposed || !isConnected || connectedRx != rx) {
        throw StateError('BLE disconnected');
      }
    }
    void cancelCheck() {
      if (isCancelled?.call() == true) throw StateError('OTA cancelled');
    }
    try {
      while (_ioResponse != null) {
        check();
        await Future<void>.delayed(const Duration(milliseconds: 10));
      }
      check();
      final id = await _requestProgramPacket(rx, 0x62, []);
      check();
      if (id.length != 6 || id.map((b) => b.toRadixString(16).padLeft(2, '0')).join().toUpperCase() != expectedDeviceId) {
        throw StateError('Wrong BLE device');
      }
      cancelCheck();
      final capacity = await _firmwareRequest(rx, 0x50, []);
      if (bytes.length > capacity) throw StateError('Firmware exceeds OTA capacity');
      cancelCheck();
      beginAttempted = true;
      if (await _firmwareRequest(rx, 0x51, signed) != 0) {
        throw StateError('Invalid OTA start offset');
      }
      onProgress(0, bytes.length);
      for (int offset = 0; offset < bytes.length;) {
        cancelCheck();
        final end = offset + 200 < bytes.length ? offset + 200 : bytes.length;
        final received = await _firmwareRequest(rx, 0x52, [
          for (int i = 0; i < 4; i++) (offset >> (8 * i)) & 255,
          ...bytes.sublist(offset, end),
        ]);
        if (received != end) throw StateError('Invalid OTA offset');
        offset = end;
        onProgress(offset, bytes.length);
      }
      cancelCheck();
      endAttempted = true;
      if (await _firmwareRequest(rx, 0x53, []) != bytes.length) {
        throw StateError('OTA finish result unknown');
      }
      // END selects the boot partition; only reconnect/version verification
      // can establish that the new firmware actually booted.
      if (await _firmwareRequest(rx, 0x55, []) != bytes.length) {
        throw StateError('OTA reboot result unknown');
      }
      for (var i = 0; i < 20 && isConnected && connectedRx == rx; i++) {
        await Future<void>.delayed(const Duration(milliseconds: 250));
      }
    } catch (e) {
      if (beginAttempted && !endAttempted && !_disposed && isConnected && connectedRx == rx) {
        try { await _firmwareRequest(rx, 0x54, []); } catch (_) {
          debugPrint('FW_ABORT result unknown');
        }
      }
      if (endAttempted) throw StateError('OTA final result requires reconnect: $e');
      rethrow;
    } finally {
      _update(() => commandBusy = false);
    }
  }

  Future<int> _firmwareRequest(BluetoothCharacteristic rx, int cmd, List<int> payload) async {
    final seq = nextSeq++;
    final frame = buildFrame(cmd, seq, payload);
    final response = Completer<List<int>>();
    _readSeq = seq;
    _readType = 0x56;
    _readResponse = response;
    try {
      for (int attempt = 0; attempt < 3; attempt++) {
        if (_disposed || !isConnected || connectedRx != rx) throw StateError('BLE disconnected');
        try {
          if (!response.isCompleted) {
            await rx.write(frame, withoutResponse: cmd == 0x52 && rx.properties.writeWithoutResponse);
          }
          final data = await response.future.timeout(Duration(seconds: cmd == 0x51 ? 12 : cmd == 0x53 ? 15 : 4));
          if (data.length != 9 || data[0] != cmd) throw const FormatException('Invalid OTA reply');
          final reply = ByteData.sublistView(Uint8List.fromList(data));
          final error = reply.getUint32(1, Endian.little);
          if (error != 0) throw StateError('FW command 0x${cmd.toRadixString(16)} error 0x${error.toRadixString(16)}');
          return reply.getUint32(5, Endian.little);
        } on TimeoutException {
          debugPrint('FW TIMEOUT: CMD=$cmd SEQ=$seq ATTEMPT=$attempt');
        }
      }
      throw TimeoutException('OTA command $cmd');
    } finally {
      _readSeq = null;
      _readType = null;
      _readResponse = null;
    }
  }

  Future<ControlProgram> readProgram() async {
    final rx = connectedRx;
    if (_disposed || !isConnected || rx == null || connecting ||
        commandBusy || pendingAck != null) {
      throw StateError('Cihaz hazır değil.');
    }
    _update(() => commandBusy = true);
    try {
      while (_ioResponse != null && isConnected && !_disposed) {
        await Future<void>.delayed(const Duration(milliseconds: 10));
      }
      int u32(List<int> b, int o) => b[o] | (b[o+1]<<8) |
          (b[o+2]<<16) | (b[o+3]<<24);
      final info = await _requestProgramPacket(rx, 0x40, []);
      if (info.length != 8) throw const FormatException('Program bilgisi geçersiz.');
      final size = u32(info, 0), crc = u32(info, 4);
      if (size == 0) throw StateError('Cihazda kayıtlı program yok.');
      if (size > 32768) throw const FormatException('Program boyutu geçersiz.');
      final bytes = <int>[];
      while (bytes.length < size) {
        final offset = bytes.length;
        final count = size - offset > 200 ? 200 : size - offset;
        final chunk = await _requestProgramPacket(rx, 0x42,
            [for (var i=0; i<4; i++) (offset >> (8*i)) & 255]);
        if (chunk.length != count + 4 || u32(chunk, 0) != offset) {
          throw const FormatException('Program paketi geçersiz.');
        }
        bytes.addAll(chunk.sublist(4));
      }
      if (calculateCRC32(bytes) != crc) throw const FormatException('Program CRC hatası.');
      final program = ControlProgram.fromJson(Map<String, dynamic>.from(jsonDecode(utf8.decode(bytes)) as Map));
      if (program.controlBlocks.isEmpty) throw const FormatException('Kontrol bloğu bulunamadı.');
      debugPrint('PROGRAM READ OK: SIZE=$size CRC=${crc.toRadixString(16)}');
      return program;
    } finally {
      _update(() => commandBusy = false);
    }
  }

  String? programTransferError;

  Future<bool> sendProgram(ControlProgram? program, {bool stopAfter = false}) async {
    programTransferError = null;
    bool fail(String message) {
      programTransferError = message;
      debugPrint('PROGRAM SEND ERROR: $message');
      return false;
    }
    final rx = connectedRx;
    if (!isConnected || rx == null || program == null ||
        commandBusy || pendingAck != null) return fail('Cihaz hazır değil veya başka bir işlem sürüyor.');
    String stage = 'Program kontrolü';
    _update(() => commandBusy = true);
    try {
      program.validateForTransfer();
      stage = 'BLE bağlantısı';
      while (_ioResponse != null || _readResponse != null) {
        if (!isConnected || connectedRx != rx || _disposed) return fail('BLE bağlantısı kesildi.');
        await Future<void>.delayed(const Duration(milliseconds: 10));
      }
      if (!isConnected || connectedRx != rx || _disposed) return fail('BLE bağlantısı kesildi.');
      if (program.requiresAnalogFormat) {
        stage = 'Analog firmware desteği';
        // Check capability before touching flash on an older firmware.
        await _analogRequest(rx);
        stopAfter = true;
      }
      if (stopAfter) {
        stage = 'Test oturumu kontrolü';
        final current = await _commissioningRequest(rx, 0xB0, []);
        if (current.mode != CommissioningMode.idle) return fail('Önce aktif test oturumunu sonlandırın.');
      }
      stage = 'Program boyutu ve biçimi';
      final programBytes = utf8.encode(jsonEncode(program.toJson()));
      debugPrint('REAL PROGRAM SIZE: ${programBytes.length} bytes');
      if (programBytes.isEmpty || programBytes.length > 32768) {
        debugPrint('PROGRAM SIZE INVALID');
        return fail('Program boyutu geçersiz (en fazla 32 KB).');
      }
      final programCRC = calculateCRC32(programBytes);
      final beginPayload = <int>[
        for (int i = 0; i < 4; i++) (programBytes.length >> (8 * i)) & 0xFF,
        for (int i = 0; i < 4; i++) (programCRC >> (8 * i)) & 0xFF,
      ];
      stage = 'Program aktarımı başlangıcı';
      var seq = nextSeq++;
      if (!await sendWithAck(rx, buildFrame(stopAfter ? 0xBA : 0x10, seq, beginPayload), seq)) {
        return fail('Cihaz yüklemeyi başlatamadı. Bağlantıyı ve manuel/test modunu kontrol edin.');
      }
      stage = 'Program paketleri';
      for (int offset = 0; offset < programBytes.length; offset += 200) {
        final end = offset + 200 < programBytes.length
            ? offset + 200
            : programBytes.length;
        seq = nextSeq++;
        final chunk = programBytes.sublist(offset, end);
        if (!await sendWithAck(rx, buildFrame(0x11, seq, chunk), seq)) return fail('Program paketinin alındığı doğrulanamadı.');
      }
      stage = 'Programın cihaza kaydedilmesi';
      seq = nextSeq++;
      final endSeq = seq;
      final statusResult = Completer<int>();
      pendingStatusSeq = endSeq;
      pendingStatus = statusResult;
      try {
        final ok = await sendWithAck(rx, buildFrame(0x12, endSeq, []), endSeq);
        if (!ok) {
          debugPrint('PROGRAM END: ACK NOT RECEIVED - RESULT UNKNOWN');
          return fail('Program sonu doğrulanamadı. Cihazdaki programı geri okuyup kontrol edin.');
        }
        // ACK confirms frame reception, not successful program activation.
        final result = await statusResult.future.timeout(const Duration(seconds: 3));
        if (stopAfter && result == 0) {
          stage = 'Cihazdaki programın geri okunması';
          final info = await _requestProgramPacket(rx, 0x40, []);
          if (info.length != 8) return fail('Cihazdaki program bilgisi okunamadı.');
          final header = ByteData.sublistView(Uint8List.fromList(info));
          if (header.getUint32(0, Endian.little) != programBytes.length ||
              header.getUint32(4, Endian.little) != programCRC) return fail('Cihazdaki program gönderilen programla aynı değil. Program kabul edilmemiş olabilir.');
          for (int offset = 0; offset < programBytes.length; offset += 200) {
            final chunk = await _requestProgramPacket(rx, 0x42,
                [for (var i = 0; i < 4; i++) (offset >> (8*i)) & 255]);
            final count = (programBytes.length - offset).clamp(0, 200).toInt();
            if (chunk.length != count + 4 ||
                ByteData.sublistView(Uint8List.fromList(chunk)).getUint32(0, Endian.little) != offset ||
                !listEquals(chunk.sublist(4), programBytes.sublist(offset, offset + count))) {
              return fail('Cihazdan geri okunan program gönderilen programla uyuşmuyor.');
            }
          }
          stage = 'STOP ve fiziksel çıkış kontrolü';
          final test = await _commissioningRequest(rx, 0xB0, []);
          if (!test.hold || test.mode != CommissioningMode.idle ||
              test.physicalOutputs != 0 ||
              await _commissioningStatus(rx, 0x31) != 0) return fail('STOP ve çıkışların kapalı olduğu doğrulanamadı. Cihazı kontrol edin.');
          debugPrint('PROGRAM LOAD + READBACK SUCCESS: STOP HOLD');
          return true;
        }
        if (!stopAfter && result == 2) {
          debugPrint('PROGRAM LOAD SUCCESS: PLC RUN');
          return true;
        } else {
          debugPrint('PROGRAM LOAD FAILED: PLC STATUS=$result');
          return fail('Beklenen PLC durumu doğrulanamadı. Cihazdaki programı kontrol edin.');
        }
      } on TimeoutException {
        debugPrint('PROGRAM END: STATUS TIMEOUT - RESULT UNKNOWN');
        return fail('$stage: Cihaz yanıtı zaman aşımına uğradı. Programı geri okuyun.');
      } finally {
        pendingStatusSeq = null;
        pendingStatus = null;
      }
    } on FormatException catch (e) {
      return fail('$stage: ${e.message}');
    } catch (e) {
      debugPrint('PROGRAM SEND DETAIL: $e');
      return fail('$stage doğrulanamadı. Cihaz bağlantısını ve durumunu kontrol edin.');
    } finally {
      if (!_disposed) _update(() => commandBusy = false);
    }
  }

  @override
  void dispose() {
    _disposed = true;
    if (scanning) unawaited(FlutterBluePlus.stopScan());
    notifySubscription?.cancel();
    connectionSubscription?.cancel();
    connectedDevice?.disconnect();
    super.dispose();
  }
}
