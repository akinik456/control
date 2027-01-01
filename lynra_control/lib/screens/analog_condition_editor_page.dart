import 'package:flutter/material.dart';
import '../models/analog_condition.dart';

Future<AnalogCondition?> editAnalogCondition(BuildContext context, AnalogCondition? original, {String? configuredUnit}) async {
  final c = original ?? const AnalogCondition(low: 120000000, hysteresis: 5000000);
  final low = TextEditingController(text: analogText(c.low));
  final high = TextEditingController(text: analogText(c.range ? c.high : 200000000));
  final hysteresis = TextEditingController(text: analogText(c.hysteresis));
  final unit = TextEditingController(text: configuredUnit ?? c.unit);
  var op = c.op;
  String? error;
  try {
    return await showDialog<AnalogCondition>(context: context, builder: (dialog) =>
      StatefulBuilder(builder: (ctx, update) {
        final range = op == AnalogOperator.between || op == AnalogOperator.outside;
        Widget number(String label, TextEditingController controller) => TextField(
          controller: controller, decoration: InputDecoration(labelText: label),
          keyboardType: const TextInputType.numberWithOptions(decimal: true, signed: true));
        return AlertDialog(
          title: const Text('A1 - Analog koşul'),
          content: SingleChildScrollView(child: Column(mainAxisSize: MainAxisSize.min, children: [
            DropdownButtonFormField<AnalogOperator>(
              value: op, decoration: const InputDecoration(labelText: 'Karşılaştırma'),
              items: [for (final item in AnalogOperator.values)
                DropdownMenuItem(value: item, child: Text(switch (item) {
                  AnalogOperator.ge => 'Büyük veya eşit (≥)',
                  AnalogOperator.gt => 'Büyük (>)',
                  AnalogOperator.le => 'Küçük veya eşit (≤)',
                  AnalogOperator.lt => 'Küçük (<)',
                  AnalogOperator.between => 'Arasında (dahil)',
                  AnalogOperator.outside => 'Aralık dışında',
                }))],
              onChanged: (v) { if (v != null) update(() { op = v; error = null; }); }),
            number(range ? 'Alt sınır' : 'Eşik', low),
            if (range) number('Üst sınır', high),
            number('Histerezis', hysteresis),
            TextField(controller: unit, readOnly: configuredUnit != null, maxLength: 16,
              decoration: const InputDecoration(labelText: 'Birim (örn. bar, °C)', counterText: '')),
            if (error != null) Padding(padding: const EdgeInsets.only(top: 8),
              child: Text(error!, style: TextStyle(color: Theme.of(ctx).colorScheme.error))),
          ])),
          actions: [
            TextButton(onPressed: () => Navigator.pop(dialog), child: const Text('Vazgeç')),
            FilledButton(onPressed: () {
              try {
                final result = AnalogCondition(channel: c.channel, op: op,
                  low: analogParse(low.text), high: range ? analogParse(high.text) : 0,
                  hysteresis: analogParse(hysteresis.text), unit: unit.text.trim());
                result.validate();
                Navigator.pop(dialog, result);
              } catch (e) { update(() { error = e is FormatException ? e.message : 'Geçersiz değer'; }); }
            }, child: const Text('Tamam')),
          ],
        );
      }));
  } finally {
    low.dispose(); high.dispose(); hysteresis.dispose(); unit.dispose();
  }
}
