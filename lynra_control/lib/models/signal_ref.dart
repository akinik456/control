/// Native engine signal encoding. Q sources and Q targets use different IDs.
class SignalRef {
  static bool isInput(int id) => id >= 1 && id <= 32;
  static bool isQSource(int id) => id >= 65 && id <= 96;
  static bool isMarker(int id) => id >= 97 && id <= 128;
  static bool isSource(int id, {bool optional = false, int physical = 32}) =>
      (optional && id == 0) || (id >= 1 && id <= physical) ||
      (id >= 65 && id <= 64 + physical) || isMarker(id);
  static bool isTarget(int id, {int physical = 32}) =>
      (id >= 1 && id <= physical) || isMarker(id);
  static String sourceLabel(int id) => id == 0 ? 'YOK' :
      isMarker(id) ? 'M${id - 96}' :
      isQSource(id) ? 'Q${id - 64}' : 'I$id';
  static String targetLabel(int id) =>
      isMarker(id) ? 'M${id - 96}' : 'Q$id';
  static List<(int, String)> get sources => [
    for (var i = 1; i <= 4; i++) (i, 'I$i'),
    for (var i = 1; i <= 4; i++) (64 + i, 'Q$i'),
    for (var i = 1; i <= 32; i++) (96 + i, 'M$i'),
  ];
  static List<(int, String)> get targets => [
    for (var i = 1; i <= 4; i++) (i, 'Q$i'),
    for (var i = 1; i <= 32; i++) (96 + i, 'M$i'),
  ];
}
