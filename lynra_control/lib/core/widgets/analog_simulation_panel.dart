import 'package:flutter/material.dart';
import '../../models/analog_condition.dart';
import '../../models/analog_input_settings.dart';

class AnalogSimulationPanel extends StatelessWidget {
  final List<int> channels;
  final Map<int, int> values, rawValues;
  final int faultMask;
  final String Function(int) unitFor;
  final AnalogInputSettings? Function(int) settingsFor;
  final int? Function(AnalogInputSettings, int) scaleRaw;
  final void Function(int, int?) onChanged, onRawChanged;
  const AnalogSimulationPanel({super.key, required this.channels, required this.values,
    required this.rawValues, required this.faultMask, required this.unitFor,
    required this.settingsFor, required this.scaleRaw,
    required this.onChanged, required this.onRawChanged});

  Future<void> _edit(BuildContext context, int channel) async {
    final settings = settingsFor(channel);
    var entered = settings == null ? analogText(values[channel] ?? 0)
        : settings.rawText(rawValues[channel] ?? settings.rawMin);
    String? error;
    await showDialog<void>(context: context, builder: (dialog) => StatefulBuilder(
      builder: (ctx, update) {
        String? preview;
        if (settings != null) {
          try {
            final raw = settings.parseRaw(entered);
            final scaled = scaleRaw(settings, raw);
            preview = scaled == null ? 'Geçersiz sinyal' :
                '${settings.formatValue(scaled)} ${settings.unit}'.trim();
          } on FormatException {
            preview = null;
          }
        }
        return AlertDialog(
          title: Text('A$channel - Analog değer'),
          content: Column(mainAxisSize: MainAxisSize.min, children: [
            if (settings != null) Text(settings.summary),
            TextFormField(initialValue: entered,
              autofocus: true, keyboardType: const TextInputType.numberWithOptions(decimal: true, signed: true),
              decoration: InputDecoration(labelText: settings == null
                ? 'Ölçeklenmiş değer' : 'Giriş sinyali (${settings.rawUnit})', errorText: error),
              onChanged: (s) => update(() { entered = s; error = null; })),
            if (preview != null) Padding(padding: const EdgeInsets.only(top: 12),
              child: Text(preview, style: Theme.of(ctx).textTheme.titleLarge)),
          ]),
          actions: [
            TextButton(onPressed: () {
              if (settings == null) { onChanged(channel, null); }
              else { onRawChanged(channel, null); }
              Navigator.pop(dialog);
            }, child: const Text('Geçersiz sinyal')),
            TextButton(onPressed: () => Navigator.pop(dialog), child: const Text('Vazgeç')),
            FilledButton(onPressed: () {
              try {
                if (settings == null) {
                  onChanged(channel, analogParse(entered));
                } else {
                  // Out-of-range numeric inputs intentionally become invalid samples.
                  onRawChanged(channel, settings.parseRaw(entered));
                }
                Navigator.pop(dialog);
              } on FormatException catch (e) { update(() { error = e.message; }); }
            }, child: const Text('Uygula')),
          ],
        );
      }));
  }

  Widget _channel(BuildContext context, int channel) {
    final settings = settingsFor(channel);
    final value = values[channel];
    final raw = rawValues[channel];
    final unit = unitFor(channel);
    final display = value == null ? 'Geçersiz' : settings == null
        ? analogText(value) : settings.formatValue(value);
    return ListTile(
      onTap: () => _edit(context, channel),
      contentPadding: EdgeInsets.zero,
      title: Text('A$channel${unit.isEmpty ? "" : " ($unit)"}'),
      subtitle: settings == null ? null : Text(raw == null
        ? settings.inputLabel : '${settings.rawText(raw)} ${settings.rawUnit}'),
      trailing: OutlinedButton(onPressed: () => _edit(context, channel),
        child: Text(display)),
    );
  }

  @override
  Widget build(BuildContext context) => Card(
    child: Padding(padding: const EdgeInsets.all(12), child: Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Text('Analog girişler', style: Theme.of(context).textTheme.titleMedium),
        for (final channel in channels) _channel(context, channel),
        if (faultMask != 0) Text('Analog sinyal geçersiz; ilgili kurallar engellendi.',
          style: TextStyle(color: Theme.of(context).colorScheme.error)),
      ],
    )),
  );
}
