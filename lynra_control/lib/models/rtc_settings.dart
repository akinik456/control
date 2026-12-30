import 'dart:typed_data';

class RtcProtocolException implements Exception {
  final int status;
  const RtcProtocolException(this.status);
  @override
  String toString() => 'RTC status $status';
}

class RtcConfig {
  final int offsetMinutes, latitudeE6, longitudeE6;
  final bool locationValid;

  const RtcConfig({
    required this.offsetMinutes,
    required this.latitudeE6,
    required this.longitudeE6,
    required this.locationValid,
  });

  bool get valid =>
      offsetMinutes >= -840 && offsetMinutes <= 840 &&
      latitudeE6 >= -90000000 && latitudeE6 <= 90000000 &&
      longitudeE6 >= -180000000 && longitudeE6 <= 180000000;

  bool sameAs(RtcConfig other) =>
      offsetMinutes == other.offsetMinutes &&
      latitudeE6 == other.latitudeE6 &&
      longitudeE6 == other.longitudeE6 &&
      locationValid == other.locationValid;

  List<int> toPayload() {
    if (!valid) throw const FormatException('RTC config range');
    final b = ByteData(16)
      ..setInt32(0, offsetMinutes, Endian.little)
      ..setInt32(4, latitudeE6, Endian.little)
      ..setInt32(8, longitudeE6, Endian.little)
      ..setInt32(12, locationValid ? 1 : 0, Endian.little);
    return b.buffer.asUint8List();
  }
}

class RtcSnapshot {
  final RtcConfig config;
  final bool clockValid, solarValid;
  final int utcSeconds, year, month, day, localSeconds;
  final int sunriseSeconds, sunsetSeconds;

  const RtcSnapshot._({
    required this.config, required this.clockValid, required this.solarValid,
    required this.utcSeconds, required this.year, required this.month,
    required this.day, required this.localSeconds,
    required this.sunriseSeconds, required this.sunsetSeconds,
  });

  factory RtcSnapshot.decode(List<int> bytes) {
    if (bytes.length == 1 && bytes[0] >= 1 && bytes[0] <= 5) {
      throw RtcProtocolException(bytes[0]);
    }
    if (bytes.length != 44 || bytes[0] != 0 || bytes[1] != 1 ||
        bytes[2] > 1 || bytes[3] > 1) {
      throw const FormatException('RTC status packet');
    }
    final b = ByteData.sublistView(Uint8List.fromList(bytes));
    final location = b.getInt32(32, Endian.little);
    final config = RtcConfig(
      offsetMinutes: b.getInt32(20, Endian.little),
      latitudeE6: b.getInt32(24, Endian.little),
      longitudeE6: b.getInt32(28, Endian.little),
      locationValid: location == 1,
    );
    final clock = bytes[2] == 1, solar = bytes[3] == 1;
    final utc = b.getUint64(4, Endian.little);
    final year = b.getUint16(12, Endian.little);
    final month = bytes[14], day = bytes[15];
    final seconds = b.getUint32(16, Endian.little);
    final sunrise = b.getUint32(36, Endian.little);
    final sunset = b.getUint32(40, Endian.little);
    if (!config.valid || (location != 0 && location != 1) ||
        (clock && (year < 2025 || year > 2100 || month < 1 ||
            month > 12 || day < 1 || day > 31 || seconds >= 86400)) ||
        (solar && (!clock || !config.locationValid ||
            sunrise >= 86400 || sunset >= 86400))) {
      throw const FormatException('RTC status range');
    }
    return RtcSnapshot._(
      config: config, clockValid: clock, solarValid: solar,
      utcSeconds: utc, year: year, month: month, day: day,
      localSeconds: seconds, sunriseSeconds: sunrise, sunsetSeconds: sunset,
    );
  }

  static List<int> utcPayload(int utcSeconds) =>
      (ByteData(8)..setUint64(0, utcSeconds, Endian.little)).buffer.asUint8List();
}
