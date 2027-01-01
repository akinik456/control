import 'package:flutter/material.dart';
import '../models/analog_condition.dart';
import '../models/analog_input_settings.dart';

/// A null dialog result means cancel; a null settings field means remove.
typedef AnalogSettingsResult = ({AnalogInputSettings? settings, bool removed});

Future<AnalogSettingsResult?> editAnalogInputSettings(BuildContext context,
    {required int channel, required AnalogInputSettings? original, required String existingUnit}) =>
    showDialog<AnalogSettingsResult>(context: context, builder: (_) =>
        _AnalogSettingsDialog(channel: channel, original: original, existingUnit: existingUnit));

class _AnalogSettingsDialog extends StatefulWidget {
  final int channel;
  final AnalogInputSettings? original;
  final String existingUnit;
  const _AnalogSettingsDialog({required this.channel, this.original, required this.existingUnit});

  @override
  State<_AnalogSettingsDialog> createState() => _AnalogSettingsDialogState();
}

class _AnalogSettingsDialogState extends State<_AnalogSettingsDialog> {
  late final TextEditingController _min, _max, _unit;
  late AnalogInputType _type;
  late int _decimals;
  String? _error;

  @override
  void initState() {
    super.initState();
    final c = widget.original ?? AnalogInputSettings(channel: widget.channel, unit: widget.existingUnit);
    _type = c.type;
    _decimals = c.decimals;
    _min = TextEditingController(text: analogText(c.engineeringMin));
    _max = TextEditingController(text: analogText(c.engineeringMax));
    _unit = TextEditingController(text: c.unit);
  }

  @override
  void dispose() {
    _min.dispose(); _max.dispose(); _unit.dispose();
    super.dispose();
  }

  void _apply() {
    try {
      final c = AnalogInputSettings(channel: widget.channel, type: _type,
        engineeringMin: analogParse(_min.text), engineeringMax: analogParse(_max.text),
        unit: _unit.text.trim(), decimals: _decimals);
      c.validate();
      Navigator.pop(context, (settings: c, removed: false));
    } on FormatException catch (e) {
      setState(() { _error = e.message; });
    }
  }

  @override
  Widget build(BuildContext context) {
    final current = _type == AnalogInputType.current;
    Widget number(String label, TextEditingController ctrl) => TextField(
      controller: ctrl, decoration: InputDecoration(labelText: label),
      keyboardType: const TextInputType.numberWithOptions(decimal: true, signed: true));
    return AlertDialog(
      title: Text('A${widget.channel} - Analog giriş ayarları'),
      content: SingleChildScrollView(child: Column(mainAxisSize: MainAxisSize.min,
        crossAxisAlignment: CrossAxisAlignment.start, children: [
          DropdownButtonFormField<AnalogInputType>(
            value: _type, decoration: const InputDecoration(labelText: 'Giriş tipi'),
            items: const [
              DropdownMenuItem(value: AnalogInputType.current, child: Text('4–20 mA')),
              DropdownMenuItem(value: AnalogInputType.voltage, child: Text('0–10 V')),
            ],
            onChanged: (v) { if (v != null) setState(() { _type = v; _error = null; }); }),
          number(current ? '4 mA karşılığı' : '0 V karşılığı', _min),
          number(current ? '20 mA karşılığı' : '10 V karşılığı', _max),
          TextField(controller: _unit, maxLength: 16,
            decoration: const InputDecoration(labelText: 'Birim (bar, °C, % vb.)', counterText: ''),
            onChanged: (_) => setState(() {})),
          DropdownButtonFormField<int>(
            value: _decimals, decoration: const InputDecoration(labelText: 'Ondalık basamak (gösterim)'),
            items: [for (var n = 0; n <= 6; n++) DropdownMenuItem(value: n, child: Text('$n'))],
            onChanged: (v) { if (v != null) setState(() { _decimals = v; }); }),
          if (_unit.text.trim() != widget.existingUnit)
            const Padding(padding: EdgeInsets.only(top: 12),
              child: Text('Birim tüm A1 koşullarında güncellenir. Eşik ve histerezis sayıları dönüştürülmez.')),
          if (_error != null) Padding(padding: const EdgeInsets.only(top: 12),
            child: Text(_error!, style: TextStyle(color: Theme.of(context).colorScheme.error))),
        ])),
      actions: [
        if (widget.original != null)
          TextButton(onPressed: () => Navigator.pop(context, (settings: null, removed: true)),
            child: const Text('Ölçeklendirmeyi kaldır')),
        TextButton(onPressed: () => Navigator.pop(context), child: const Text('Vazgeç')),
        FilledButton(onPressed: _apply, child: const Text('Uygula')),
      ],
    );
  }
}
