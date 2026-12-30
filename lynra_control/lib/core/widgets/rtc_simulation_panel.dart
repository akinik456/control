import 'package:flutter/material.dart';
import 'package:geolocator/geolocator.dart';
import '../../models/rtc_simulation.dart';

class RtcSimulationPanel extends StatefulWidget {
  final DateTime civilTime;
  final SimulationLocation? location;
  final bool needsSolar;
  final int faultMask;
  final ValueChanged<DateTime> onTimeChanged;
  final ValueChanged<SimulationLocation?> onLocationChanged;
  final ({int sunrise, int sunset})? Function(DateTime, SimulationLocation?) solarTimes;
  const RtcSimulationPanel({
    super.key, required this.civilTime, required this.location,
    required this.needsSolar, required this.faultMask,
    required this.onTimeChanged, required this.onLocationChanged,
    required this.solarTimes,
  });
  @override
  State<RtcSimulationPanel> createState() => _RtcSimulationPanelState();
}

class _RtcSimulationPanelState extends State<RtcSimulationPanel> {
  bool _busy = false;

  @override
  void initState() {
    super.initState();
    if (widget.needsSolar && widget.location == null) {
      WidgetsBinding.instance.addPostFrameCallback((_) {
        if (mounted) _getLocation();
      });
    }
  }

  Future<void> _getLocation() async {
    if (_busy) return;
    setState(() => _busy = true);
    SimulationLocation? loc;
    try {
      if (!await Geolocator.isLocationServiceEnabled()) return;
      var permission = await Geolocator.checkPermission();
      if (permission == LocationPermission.denied) {
        permission = await Geolocator.requestPermission();
      }
      if (permission != LocationPermission.whileInUse &&
          permission != LocationPermission.always) return;
      final p = await Geolocator.getCurrentPosition(
        locationSettings: const LocationSettings(
          accuracy: LocationAccuracy.high,
          timeLimit: Duration(seconds: 30),
        ),
      ).timeout(const Duration(seconds: 35));
      final value = SimulationLocation(p.latitude, p.longitude,
          DateTime.now().timeZoneOffset.inMinutes);
      if (value.valid) loc = value;
    } catch (_) {
      // Missing permission, disabled location or unavailable fix.
    } finally {
      if (mounted) {
        setState(() => _busy = false);
        widget.onLocationChanged(loc);
      }
    }
  }

  String _two(int n) => n.toString().padLeft(2, '0');
  String _date(DateTime d) => '${_two(d.day)}.${_two(d.month)}.${d.year}';
  String _time(DateTime d) =>
      '${_two(d.hour)}:${_two(d.minute)}:${_two(d.second)}';

  Future<void> _pickDate() async {
    final d = widget.civilTime;
    final first = DateTime(2000), last = DateTime(2099, 12, 31);
    final requested = DateTime(d.year, d.month, d.day);
    final initial = requested.isBefore(first) ? first :
        requested.isAfter(last) ? last : requested;
    final value = await showDatePicker(context: context,
        initialDate: initial, firstDate: first, lastDate: last);
    if (mounted && value != null) {
      widget.onTimeChanged(DateTime.utc(value.year, value.month, value.day,
          d.hour, d.minute, d.second));
    }
  }

  Future<void> _pickTime() async {
    final d = widget.civilTime;
    final value = await showTimePicker(context: context,
        initialTime: TimeOfDay(hour: d.hour, minute: d.minute),
        builder: (context, child) => MediaQuery(
          data: MediaQuery.of(context).copyWith(alwaysUse24HourFormat: true),
          child: child!,
        ));
    if (mounted && value != null) {
      widget.onTimeChanged(DateTime.utc(d.year, d.month, d.day,
          value.hour, value.minute));
    }
  }

  void _goSolar(bool sunrise) {
    final d = widget.civilTime;
    final result = widget.solarTimes(d, widget.location);
    if (result == null) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(content: Text('Bu tarih için güneş saati hesaplanamadı.')),
      );
      return;
    }
    final seconds = sunrise ? result.sunrise : result.sunset;
    widget.onTimeChanged(DateTime.utc(d.year, d.month, d.day)
        .add(Duration(seconds: seconds > 0 ? seconds - 1 : 0)));
  }

  @override
  Widget build(BuildContext context) {
    final d = widget.civilTime;
    final ready = widget.location?.valid ?? false;
    return Card(
      child: Padding(
        padding: const EdgeInsets.all(12),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Text('Sanal cihaz saati', style: Theme.of(context).textTheme.titleMedium),
            const SizedBox(height: 4),
            Wrap(spacing: 8, runSpacing: 4, children: [
              OutlinedButton.icon(onPressed: _pickDate,
                icon: const Icon(Icons.calendar_today_outlined),
                label: Text(_date(d))),
              OutlinedButton.icon(onPressed: _pickTime,
                icon: const Icon(Icons.schedule), label: Text(_time(d))),
              TextButton(onPressed: () => widget.onTimeChanged(simulationCivilTime()),
                child: const Text('Şimdi')),
            ]),
            if (widget.needsSolar) ...[
              Text(_busy ? 'Konum alınıyor…' : ready
                  ? 'Konum hazır' : 'Konum alınamadı'),
              if (!ready && !_busy)
                TextButton(onPressed: _getLocation, child: const Text('Konumu al')),
              if (ready)
                Wrap(spacing: 8, children: [
                  TextButton(onPressed: () => _goSolar(true),
                    child: const Text('Gün doğumuna git')),
                  TextButton(onPressed: () => _goSolar(false),
                    child: const Text('Gün batımına git')),
                ]),
            ],
            if (widget.faultMask != 0)
              Text('Zaman hesabı geçersiz: Kural ${[
                for (var i = 0; i < 32; i++)
                  if ((widget.faultMask & (1 << i)) != 0) i + 1
              ].join(', ')}',
                style: TextStyle(color: Theme.of(context).colorScheme.error)),
            const Text('Tarih veya saat değişirse test baştan başlar.',
              style: TextStyle(fontSize: 12)),
          ],
        ),
      ),
    );
  }
}
