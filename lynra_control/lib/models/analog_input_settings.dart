import 'analog_condition.dart';

/// The enum order matches lynra_analog_input_type_t in the shared C library.
enum AnalogInputType { voltage, current }

class AnalogInputSettings {
  final int channel;
  final AnalogInputType type;
  /// Engineering values are signed micro-units (six decimal places).
  final int engineeringMin, engineeringMax;
  final String unit;
  final int decimals;

  const AnalogInputSettings({
    this.channel = 1,
    this.type = AnalogInputType.current,
    this.engineeringMin = 0,
    this.engineeringMax = 100000000,
    this.unit = '',
    this.decimals = 1,
  });

  String get inputLabel => type == AnalogInputType.current ? '4–20 mA' : '0–10 V';
  String get rawUnit => type == AnalogInputType.current ? 'mA' : 'V';
  int get rawMin => type == AnalogInputType.current ? 4000 : 0;
  int get rawMax => type == AnalogInputType.current ? 20000 : 10000000;

  void validate() {
    if (channel < 1 || channel > 8 ||
        engineeringMin < -analogLimit || engineeringMin > analogLimit ||
        engineeringMax < -analogLimit || engineeringMax > analogLimit ||
        engineeringMin == engineeringMax || unit.length > 16 ||
        decimals < 0 || decimals > 6) {
      throw const FormatException('Geçersiz analog giriş ayarları.');
    }
  }

  /// Raw integer in µA or µV, exactly as expected by the native C function.
  int parseRaw(String text) {
    final value = analogParse(text);
    if (type == AnalogInputType.current) {
      if (value % 1000 != 0) {
        throw const FormatException('mA için en çok 3 ondalık basamak girin.');
      }
      return value ~/ 1000;
    }
    return value;
  }

  bool acceptsRaw(int raw) => raw >= rawMin && raw <= rawMax;
  String rawText(int raw) => analogText(type == AnalogInputType.current ? raw * 1000 : raw);

  /// Decimals are for display only; comparisons retain all six decimals.
  String formatValue(int value) {
    var factor = 1;
    for (var n = decimals; n < 6; n++) { factor *= 10; }
    final magnitude = (value.abs() + factor ~/ 2) ~/ factor;
    var base = 1;
    for (var n = 0; n < decimals; n++) { base *= 10; }
    final sign = value < 0 && magnitude != 0 ? '-' : '';
    final fraction = decimals == 0 ? '' : ',${(magnitude % base).toString().padLeft(decimals, '0')}';
    return '$sign${magnitude ~/ base}$fraction';
  }

  String get summary => '$inputLabel → ${analogText(engineeringMin)}…${analogText(engineeringMax)}${unit.isEmpty ? "" : " $unit"}';

  Map<String, dynamic> toJson() {
    validate();
    return {'channel': channel, 'type': type.name, 'engineeringMin': engineeringMin,
      'engineeringMax': engineeringMax, 'unit': unit, 'decimals': decimals};
  }

  factory AnalogInputSettings.fromJson(Map<String, dynamic> json) {
    final type = json['type'];
    if (type != 'voltage' && type != 'current') {
      throw const FormatException('Geçersiz analog giriş tipi.');
    }
    if (json['channel'] is! int || json['engineeringMin'] is! int ||
        json['engineeringMax'] is! int || json['unit'] is! String ||
        json['decimals'] is! int) {
      throw const FormatException('Geçersiz analog giriş ayarları.');
    }
    final settings = AnalogInputSettings(channel: json['channel'] as int,
      type: AnalogInputType.values.byName(type as String),
      engineeringMin: json['engineeringMin'] as int,
      engineeringMax: json['engineeringMax'] as int,
      unit: json['unit'] as String, decimals: json['decimals'] as int);
    settings.validate();
    return settings;
  }
}
