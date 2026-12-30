enum RtcConditionType { weekly, calendar, astronomical }
enum RtcCalendarMode { once, monthly, yearly }
enum RtcReference { fixed, sunrise, sunset }

String _two(int n) => n.toString().padLeft(2, '0');
String rtcTimeText(int second) {
  final h = _two(second ~/ 3600), m = _two(second ~/ 60 % 60);
  return second % 60 == 0 ? '$h:$m' : '$h:$m:${_two(second % 60)}';
}

int _integer(Object? v, int min, int max) {
  if (v is! int || v < min || v > max) {
    throw const FormatException('Geçersiz zaman koşulu değeri.');
  }
  return v;
}

Map<String, dynamic> _map(Object? v) {
  if (v is! Map) throw const FormatException('Geçersiz zaman koşulu.');
  return Map<String, dynamic>.from(v);
}

class RtcDate {
  final int year, month, day;
  const RtcDate(this.year, this.month, this.day);

  static int daysInMonth(int year, int month) =>
      DateTime.utc(year, month + 1, 0).day;

  Map<String, dynamic> toJson(RtcCalendarMode mode) => {
    if (mode == RtcCalendarMode.once) 'year': year,
    if (mode != RtcCalendarMode.monthly) 'month': month,
    'day': day,
  };

  factory RtcDate.fromJson(Map<String, dynamic> json, RtcCalendarMode mode) {
    final y = mode == RtcCalendarMode.once
        ? _integer(json['year'], 2000, 2099) : 2000;
    final m = mode == RtcCalendarMode.monthly
        ? 1 : _integer(json['month'], 1, 12);
    final d = _integer(json['day'], 1,
        mode == RtcCalendarMode.monthly ? 31 : daysInMonth(y, m));
    return RtcDate(y, m, d);
  }

  String text(RtcCalendarMode mode) => switch (mode) {
    RtcCalendarMode.once => '${_two(day)}.${_two(month)}.$year',
    RtcCalendarMode.monthly => '$day',
    RtcCalendarMode.yearly => '${_two(day)}.${_two(month)}',
  };
}

class RtcEndpoint {
  final RtcReference reference;
  final int seconds;
  const RtcEndpoint(this.reference, this.seconds);

  Map<String, dynamic> toJson() => {
    'reference': reference.name, 'seconds': seconds,
  };
  factory RtcEndpoint.fromJson(Map<String, dynamic> json, {required bool end}) {
    final reference = RtcReference.values.byName(json['reference'] as String);
    final seconds = _integer(json['seconds'],
        reference == RtcReference.fixed ? 0 : -35999,
        reference == RtcReference.fixed ? (end ? 86400 : 86399) : 35999);
    return RtcEndpoint(reference, seconds);
  }

  String get text {
    if (reference == RtcReference.fixed) return rtcTimeText(seconds);
    final base = reference == RtcReference.sunrise ? 'Gün doğumu' : 'Gün batımı';
    if (seconds == 0) return base;
    final n = seconds.abs();
    final offset = n % 60 == 0 ? '${n ~/ 60} dk' : '${n ~/ 60} dk ${n % 60} sn';
    return '$base ${seconds < 0 ? '−' : '+'}$offset';
  }
}

/// Typed representation of the ESP firmware v3 RTC condition payload.
class RtcCondition {
  final RtcConditionType type;
  final int weekdays, startSecond, endSecond;
  final RtcCalendarMode mode;
  final RtcDate startDate, endDate;
  final RtcEndpoint start, end;

  const RtcCondition._(this.type, {
    this.weekdays = 127, this.startSecond = 28800, this.endSecond = 64800,
    this.mode = RtcCalendarMode.once,
    this.startDate = const RtcDate(2000, 1, 1),
    this.endDate = const RtcDate(2000, 1, 1),
    this.start = const RtcEndpoint(RtcReference.sunset, 0),
    this.end = const RtcEndpoint(RtcReference.sunrise, 0),
  });

  factory RtcCondition.weekly(int weekdays, int start, int end) =>
      RtcCondition.fromJson({
        'type': 'weekly', 'weekdays': weekdays,
        'startSecond': start, 'endSecond': end,
      });
  factory RtcCondition.calendar(RtcCalendarMode mode, RtcDate start, RtcDate end) =>
      RtcCondition.fromJson({
        'type': 'calendar', 'mode': mode.name,
        'start': start.toJson(mode), 'end': end.toJson(mode),
      });
  factory RtcCondition.astronomical(int weekdays, RtcEndpoint start, RtcEndpoint end) =>
      RtcCondition.fromJson({
        'type': 'astronomical', 'weekdays': weekdays,
        'start': start.toJson(), 'end': end.toJson(),
      });

  factory RtcCondition.fromJson(Map<String, dynamic> json) {
    final type = RtcConditionType.values.byName(json['type'] as String);
    switch (type) {
      case RtcConditionType.weekly:
        final days = _integer(json['weekdays'], 1, 127);
        final start = _integer(json['startSecond'], 0, 86399);
        final end = _integer(json['endSecond'], 0, 86400);
        if (start == end) throw const FormatException('Başlangıç ve bitiş aynı olamaz.');
        return RtcCondition._(type, weekdays: days, startSecond: start, endSecond: end);
      case RtcConditionType.calendar:
        final mode = RtcCalendarMode.values.byName(json['mode'] as String);
        final start = RtcDate.fromJson(_map(json['start']), mode);
        final end = RtcDate.fromJson(_map(json['end']), mode);
        if (mode == RtcCalendarMode.once &&
            DateTime.utc(start.year,start.month,start.day).isAfter(
                DateTime.utc(end.year,end.month,end.day))) {
          throw const FormatException('Bitiş tarihi başlangıçtan önce olamaz.');
        }
        return RtcCondition._(type, mode: mode, startDate: start, endDate: end);
      case RtcConditionType.astronomical:
        final days = _integer(json['weekdays'], 1, 127);
        final start = RtcEndpoint.fromJson(_map(json['start']), end: false);
        final end = RtcEndpoint.fromJson(_map(json['end']), end: true);
        if (start.reference == end.reference && start.seconds == end.seconds) {
          throw const FormatException('Başlangıç ve bitiş aynı olamaz.');
        }
        return RtcCondition._(type, weekdays: days, start: start, end: end);
    }
  }

  Map<String, dynamic> toJson() => switch (type) {
    RtcConditionType.weekly => {
      'type': type.name, 'weekdays': weekdays,
      'startSecond': startSecond, 'endSecond': endSecond,
    },
    RtcConditionType.calendar => {
      'type': type.name, 'mode': mode.name,
      'start': startDate.toJson(mode), 'end': endDate.toJson(mode),
    },
    RtcConditionType.astronomical => {
      'type': type.name, 'weekdays': weekdays,
      'start': start.toJson(), 'end': end.toJson(),
    },
  };

  String get label => switch (type) {
    RtcConditionType.weekly => 'Haftalık',
    RtcConditionType.calendar => 'Takvim',
    RtcConditionType.astronomical => 'Astronomik',
  };

  static const dayNames = ['Pzt', 'Sal', 'Çar', 'Per', 'Cum', 'Cmt', 'Paz'];
  String get dayText => weekdays == 127 ? 'Her gün' : [
    for (var i=0; i<7; i++) if ((weekdays & (1 << i)) != 0) dayNames[i],
  ].join(', ');

  String get summary => switch (type) {
    RtcConditionType.weekly =>
      '$dayText ${rtcTimeText(startSecond)}–${rtcTimeText(endSecond)}',
    RtcConditionType.calendar =>
      '${switch (mode) {RtcCalendarMode.once => 'Tek sefer', RtcCalendarMode.monthly => 'Her ay', RtcCalendarMode.yearly => 'Her yıl'}} '
      '${startDate.text(mode)}–${endDate.text(mode)}',
    RtcConditionType.astronomical => '$dayText ${start.text} → ${end.text}',
  };
}
