import 'dart:convert';
import 'dart:typed_data';
import 'analog_input_settings.dart';

/// BF v1; no physical measurement is synthesized when hardware is absent.
class AnalogDeviceSnapshot {
  final int flags, raw, scaled;
  final AnalogInputSettings? settings;
  const AnalogDeviceSnapshot(this.flags, this.raw, this.scaled, this.settings);
  bool get used => (flags & 2) != 0;
  bool get present => (flags & 4) != 0;
  bool get valid => (flags & 8) != 0;
  bool get test => (flags & 16) != 0;
  bool get benchEnabled => (flags & 32) != 0;
  bool get hardwareReady => (flags & 64) != 0;

  factory AnalogDeviceSnapshot.decode(List<int> bytes) {
    if (bytes.length < 33 || bytes[0] != 1 ||
        (bytes[1] & 128) != 0 || bytes[2] > 1 || bytes[3] > 6 ||
        bytes[32] > 48 || bytes.length != 33 + bytes[32]) {
      throw const FormatException('Analog BLE yanıtı geçersiz.');
    }
    final b = ByteData.sublistView(Uint8List.fromList(bytes));
    final flags = bytes[1];
    final configured = (flags & 1) != 0;
    final present = (flags & 4) != 0;
    final valid = (flags & 8) != 0;
    if ((!configured && (flags & 14) != 0) || (valid && !present)) {
      throw const FormatException('Analog BLE durum bilgisi geçersiz.');
    }
    final raw = b.getInt32(4, Endian.little);
    final scaled = b.getInt64(8, Endian.little);
    final settings = configured ? AnalogInputSettings(
      type: AnalogInputType.values[bytes[2]], decimals: bytes[3],
      engineeringMin: b.getInt64(16, Endian.little),
      engineeringMax: b.getInt64(24, Endian.little),
      unit: utf8.decode(bytes.sublist(33))) : null;
    settings?.validate();
    if (valid && !(settings?.acceptsRaw(raw) ?? false)) {
      throw const FormatException('Analog BLE ölçümü geçersiz.');
    }
    return AnalogDeviceSnapshot(flags, raw, scaled, settings);
  }

  String get rawText => present && settings != null
      ? '${settings!.rawText(raw)} ${settings!.rawUnit}' : '—';
  String get valueText => valid && settings != null
      ? '${settings!.formatValue(scaled)} ${settings!.unit}'.trim() : '—';
}
