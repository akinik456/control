import 'dart:typed_data';

enum CommissioningMode { idle, inputs, outputs, program }

/// Firmware B1 payload: status, mode, hold and seven little-endian masks.
class CommissioningSnapshot {
  final CommissioningMode mode;
  final bool hold;
  final int physicalInputs, effectiveInputs, logicalOutputs, physicalOutputs;
  final int markers, forceMask, forceValues;

  const CommissioningSnapshot({
    required this.mode, required this.hold,
    required this.physicalInputs, required this.effectiveInputs,
    required this.logicalOutputs, required this.physicalOutputs,
    required this.markers, required this.forceMask, required this.forceValues,
  });

  factory CommissioningSnapshot.decode(List<int> bytes) {
    if (bytes.length != 31 || bytes[0] > 1 || bytes[1] > 3 || bytes[2] > 1) {
      throw const FormatException('Invalid commissioning response');
    }
    if (bytes[0] != 1) throw StateError('Commissioning command rejected');
    final data = ByteData.sublistView(Uint8List.fromList(bytes));
    int mask(int n) => data.getUint32(3 + 4 * n, Endian.little);
    final mode = CommissioningMode.values[bytes[1]];
    if (mode != CommissioningMode.idle && bytes[2] != 1) {
      throw const FormatException('Commissioning hold not confirmed');
    }
    if ((mode == CommissioningMode.inputs || mode == CommissioningMode.program) &&
        mask(3) != 0) {
      throw StateError('Physical output inhibit not confirmed');
    }
    return CommissioningSnapshot(
      mode: mode, hold: bytes[2] == 1, physicalInputs: mask(0),
      effectiveInputs: mask(1), logicalOutputs: mask(2), physicalOutputs: mask(3),
      markers: mask(4), forceMask: mask(5), forceValues: mask(6),
    );
  }

  bool bit(int bits, int index) => (bits & (1 << index)) != 0;
  int source(int index) => !bit(forceMask, index) ? 0 : (bit(forceValues, index) ? 2 : 1);
}
