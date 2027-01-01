// The native ABI uses signed engineering micro-units, not floating point.
enum AnalogOperator { ge, gt, le, lt, between, outside }

const analogLimit = 1000000000000000;
const analogScale = 1000000;

int analogParse(String text) {
  final m = RegExp(r'^([+-]?)(\d+)(?:[.,](\d{1,6}))?$').firstMatch(text.trim());
  if (m == null) throw const FormatException('En çok 6 ondalık basamaklı sayı girin.');
  final whole = int.tryParse(m[2]!);
  if (whole == null || whole > analogLimit ~/ analogScale) {
    throw const FormatException('Analog değer sınır dışında.');
  }
  final value = (whole * analogScale + int.parse((m[3] ?? '').padRight(6, '0'))) *
      (m[1] == '-' ? -1 : 1);
  if (value.abs() > analogLimit) throw const FormatException('Analog değer sınır dışında.');
  return value;
}

String analogText(int value) {
  final n = value.abs();
  final fraction = (n % analogScale).toString().padLeft(6, '0').replaceFirst(RegExp(r'0+$'), '');
  return '${value < 0 ? "-" : ""}${n ~/ analogScale}${fraction.isEmpty ? "" : ",$fraction"}';
}

class AnalogCondition {
  final int channel, low, high, hysteresis;
  final AnalogOperator op;
  final String unit;
  const AnalogCondition({this.channel = 1, this.op = AnalogOperator.ge,
    this.low = 0, this.high = 0, this.hysteresis = 0, this.unit = ''});

  bool get range => op == AnalogOperator.between || op == AnalogOperator.outside;
  void validate() {
    bool bounded(int n) => n.abs() <= analogLimit;
    if (channel < 1 || channel > 8 || !bounded(low) || !bounded(high) ||
        hysteresis < 0 || !bounded(hysteresis) || unit.length > 16 ||
        (!range && (high != 0 || !bounded(low-hysteresis) || !bounded(low+hysteresis))) ||
        (range && high <= low) ||
        (op == AnalogOperator.between && (!bounded(low-hysteresis) || !bounded(high+hysteresis))) ||
        (op == AnalogOperator.outside && hysteresis > (high-low) ~/ 2)) {
      throw const FormatException('Geçersiz analog eşik, aralık veya histerezis.');
    }
  }
  Map<String, dynamic> toJson() {
    validate();
    return {'channel': channel, 'op': op.name, 'low': low, 'high': high,
      'hysteresis': hysteresis, 'unit': unit};
  }
  factory AnalogCondition.fromJson(Map<String, dynamic> json) {
    final c = AnalogCondition(channel: json['channel'] as int,
      op: AnalogOperator.values.byName(json['op'] as String),
      low: json['low'] as int, high: json['high'] as int,
      hysteresis: json['hysteresis'] as int, unit: json['unit'] as String? ?? '');
    c.validate();
    return c;
  }
  String get summary {
    final sign = switch (op) {
      AnalogOperator.ge => '≥', AnalogOperator.gt => '>',
      AnalogOperator.le => '≤', AnalogOperator.lt => '<',
      AnalogOperator.between => 'arasında', AnalogOperator.outside => 'dışında',
    };
    final limit = range ? '${analogText(low)}–${analogText(high)} $sign' : '$sign ${analogText(low)}';
    return 'A$channel $limit${unit.isEmpty ? "" : " $unit"}${hysteresis == 0 ? "" : " (H: ${analogText(hysteresis)})"}';
  }
}
