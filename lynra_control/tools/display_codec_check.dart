import 'dart:convert';
import '../lib/models/display_settings.dart';

void check(bool ok, String message) {
  if (!ok) throw StateError(message);
}

void main() {
  final record = List<int>.filled(DisplaySettings.recordSize, 0);
  record.setRange(0, 12, [0x4c, 0x44, 0x43, 0x46, 1, 2, 0, 3, 2, 0, 4, 0]);
  final titles = ['ÜRETİM', 'SÜRE', 'ÇALIŞMA'];
  final units = ['ADET', 'SN', 'SAAT'];
  final heads = [
    [1, 1, 11, 7, 0, 0, 3, 0xe0, 7],
    [2, 1, 10, 9, 1, 1, 2, 0xff, 7],
    [3, 1, 12, 33, 3, 3, 2, 0xe0, 0xff],
  ];
  for (var i = 0; i < 3; i++) {
    final start = 12 + i * 83;
    record.setRange(start, start + 9, heads[i]);
    final title = utf8.encode(titles[i]), unit = utf8.encode(units[i]);
    record.setRange(start + 9, start + 9 + title.length, title);
    record.setRange(start + 58, start + 58 + unit.length, unit);
  }
  final source = DisplaySettings(record, 7);
  check(source.mode == 2 && source.rotation == 0 && source.layout == 3, 'header');
  check(source.standardSeconds == 2 && source.customSeconds == 4, 'durations');
  for (var i = 0; i < 3; i++) {
    check(source.fieldTitle(i) == titles[i] && source.fieldUnit(i) == units[i], 'UTF-8');
  }
  final next = source.withGeneral(mode: 1, rotation: 3,
      standardSeconds: 3600, customSeconds: 5);
  check(next.mode == 1 && next.rotation == 3 &&
      next.standardSeconds == 3600 && next.customSeconds == 5, 'new header');
  check(next.revision == 7 && source.standardSeconds == 2, 'immutable snapshot');
  for (var i = 0; i < record.length; i++) {
    if (i == 5 || i == 6 || (i >= 8 && i <= 11)) continue;
    check(source.bytes[i] == next.bytes[i], 'unexpected byte modification at $i');
  }
  check(next.bytes[8] == 0x10 && next.bytes[9] == 0x0e, 'little endian');
  try {
    source.withGeneral(mode: 1, rotation: 4, standardSeconds: 2, customSeconds: 5);
    throw StateError('invalid rotation accepted');
  } on FormatException {
    // expected
  }
  try {
    DisplaySettings(record.sublist(0, 343), 0);
    throw StateError('truncated record accepted');
  } on FormatException {
    // expected
  }
  print('TFT LDCF codec PASS');
}
