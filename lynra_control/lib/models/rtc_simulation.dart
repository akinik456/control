import 'control_program.dart';
import 'rtc_condition.dart';

/// Local wall-clock time is represented using DateTime.utc simply as a civil
/// calendar counter. It must not be converted to UTC or local time again.
DateTime simulationCivilTime([DateTime? time]) {
  final t = time ?? DateTime.now();
  return DateTime.utc(t.year, t.month, t.day, t.hour, t.minute, t.second,
      t.millisecond);
}

class SimulationLocation {
  final double latitude, longitude;
  final int offsetMinutes;
  const SimulationLocation(this.latitude, this.longitude, this.offsetMinutes);
  bool get valid => latitude.isFinite && longitude.isFinite &&
      latitude.abs() <= 90 && longitude.abs() <= 180 &&
      offsetMinutes >= -840 && offsetMinutes <= 840;
}

bool programNeedsSolar(ControlProgram program) => program.controlBlocks.any(
  (block) => block.groups.any((rule) => rule.effectiveConditions.any((condition) {
    final rtc = condition.rtc;
    return rtc != null && rtc.type == RtcConditionType.astronomical &&
        (rtc.start.reference != RtcReference.fixed ||
         rtc.end.reference != RtcReference.fixed);
  })),
);
