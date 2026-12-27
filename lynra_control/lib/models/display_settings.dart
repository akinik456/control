import 'dart:convert';
import 'dart:typed_data';

/// Version 1 of the firmware's LDCF record.
class DisplaySettings {
  static const int recordSize = 344;
  static const int headerSize = 12;
  static const int fieldSize = 83;
  final List<int> bytes;
  final int revision;

  DisplaySettings(List<int> record, this.revision)
      : bytes = List<int>.unmodifiable(record) {
    if (bytes.length != recordSize ||
        bytes.any((b) => b < 0 || b > 255) ||
        bytes[0] != 0x4c || bytes[1] != 0x44 ||
        bytes[2] != 0x43 || bytes[3] != 0x46 ||
        bytes[4] != 1 || mode > 2 || rotation > 3 ||
        layout < 1 || layout > 4 ||
        standardSeconds < 1 || standardSeconds > 3600 ||
        customSeconds < 1 || customSeconds > 3600) {
      throw const FormatException('Invalid LDCF V1 settings');
    }
    // Verify that active field text can be decoded before exposing it to UI.
    for (var i = 0; i < layout; i++) {
      fieldTitle(i);
      fieldUnit(i);
    }
  }

  int get mode => bytes[5];
  int get rotation => bytes[6];
  int get layout => bytes[7];
  int get standardSeconds => bytes[8] | (bytes[9] << 8);
  int get customSeconds => bytes[10] | (bytes[11] << 8);

  int _fieldOffset(int i) {
    if (i < 0 || i >= layout) throw RangeError.index(i, bytes);
    return headerSize + i * fieldSize;
  }

  String _text(int start, int length) {
    final data = bytes.sublist(start, start + length);
    final end = data.indexOf(0);
    if (end < 0) throw const FormatException('Unterminated LDCF string');
    return utf8.decode(data.sublist(0, end));
  }

  String fieldTitle(int i) => _text(_fieldOffset(i) + 9, 49);
  String fieldUnit(int i) => _text(_fieldOffset(i) + 58, 25);
  int fieldRule(int i) => bytes[_fieldOffset(i)];
  int fieldAction(int i) => bytes[_fieldOffset(i) + 1];

  DisplayField field(int i) {
    final o = _fieldOffset(i);
    return DisplayField(
      rule: bytes[o], action: bytes[o+1], actionType: bytes[o+2],
      fieldId: bytes[o+3], format: bytes[o+4], decimals: bytes[o+5],
      fontSize: bytes[o+6], color: bytes[o+7] | (bytes[o+8] << 8),
      title: fieldTitle(i), unit: fieldUnit(i),
    );
  }

  DisplaySettings withFields(List<DisplayField> fields) {
    if (fields.isEmpty || fields.length > 4) {
      throw const FormatException('Invalid CUSTOM layout');
    }
    final data = Uint8List.fromList(bytes);
    data[7] = fields.length;
    data.fillRange(headerSize, recordSize, 0);
    for (var i = 0; i < fields.length; i++) {
      final f = fields[i];
      f.validate();
      final o = headerSize + i * fieldSize;
      data.setRange(o, o+9, [
        f.rule, f.action, f.actionType, f.fieldId, f.format, f.decimals,
        f.fontSize, f.color & 255, f.color >> 8,
      ]);
      final title = utf8.encode(f.title), unit = utf8.encode(f.unit);
      data.setRange(o+9, o+9+title.length, title);
      data.setRange(o+58, o+58+unit.length, unit);
    }
    return DisplaySettings(data, revision);
  }

  /// Change only the display policy and orientation header, preserving sources.
  DisplaySettings withGeneral({
    required int mode,
    required int rotation,
    required int standardSeconds,
    required int customSeconds,
  }) {
    if (mode < 0 || mode > 2 || rotation < 0 || rotation > 3 ||
        standardSeconds < 1 || standardSeconds > 3600 ||
        customSeconds < 1 || customSeconds > 3600) {
      throw const FormatException('Invalid general display settings');
    }
    final data = Uint8List.fromList(bytes);
    data[5] = mode;
    data[6] = rotation;
    final view = ByteData.sublistView(data);
    view.setUint16(8, standardSeconds, Endian.little);
    view.setUint16(10, customSeconds, Endian.little);
    return DisplaySettings(data, revision);
  }
}

/// One active field in the firmware's 83-byte wire record.
class DisplayField {
  final int rule, action, actionType, fieldId, format, decimals, fontSize, color;
  final String title, unit;

  const DisplayField({
    required this.rule, required this.action, required this.actionType,
    required this.fieldId, required this.format, required this.decimals,
    required this.fontSize, required this.color, required this.title,
    required this.unit,
  });

  static bool validText(String text, int maxGlyphs) {
    const turkish = 'ÇçÖöÜüĞğİıŞş';
    return text.runes.length <= maxGlyphs &&
        text.runes.every((r) => (r >= 32 && r <= 126) ||
            turkish.runes.contains(r));
  }

  void validate() {
    if (rule < 1 || rule > 32 || action < 1 || action > 8 ||
        actionType < 2 || actionType > 22 || fieldId < 0 || fieldId > 42 ||
        format < 0 || format > 4 || decimals < 0 || decimals > 6 ||
        ((format == 0 || format == 4) && decimals != 0) ||
        fontSize < 1 || fontSize > 3 || color < 0 || color > 65535 ||
        !validText(title, 24) || !validText(unit, 12)) {
      throw const FormatException('Invalid CUSTOM field');
    }
  }
}
