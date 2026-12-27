import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../core/theme/app_preferences.dart';
import '../models/display_settings.dart';
import '../models/display_sources.dart';

String _t(String tr, String en) => AppPreferences.instance.isTurkish ? tr : en;

Color _rgb565(int value) => Color.fromARGB(
    255, ((value >> 11) & 31) * 255 ~/ 31,
    ((value >> 5) & 63) * 255 ~/ 63, (value & 31) * 255 ~/ 31);

class DisplayCustomPage extends StatefulWidget {
  final DisplaySettings settings;
  final List<DisplayActionSource> sources;
  final String programName;

  const DisplayCustomPage({super.key, required this.settings,
      required this.sources, required this.programName});

  @override
  State<DisplayCustomPage> createState() => _DisplayCustomPageState();
}

class _DisplayCustomPageState extends State<DisplayCustomPage> {
  late int _layout;
  late List<DisplayField?> _fields;

  @override
  void initState() {
    super.initState();
    _layout = widget.settings.layout;
    _fields = List<DisplayField?>.generate(4,
      (i) => i < _layout ? widget.settings.field(i) : null);
  }

  bool get _complete => List.generate(_layout, (i) => _fields[i])
      .every((f) => f != null && DisplaySources.valid(widget.sources, f));

  Future<void> _edit(int i) async {
    final field = await Navigator.of(context).push<DisplayField>(
      MaterialPageRoute(builder: (_) => _DisplayFieldPage(
        index: i, field: _fields[i], sources: widget.sources,
      )),
    );
    if (mounted && field != null) setState(() => _fields[i] = field);
  }

  @override
  Widget build(BuildContext context) => Scaffold(
    appBar: AppBar(title: Text(_t('CUSTOM alanları', 'CUSTOM fields'))),
    body: Center(child: ConstrainedBox(
      constraints: const BoxConstraints(maxWidth: 500),
      child: ListView(padding: const EdgeInsets.all(16), children: [
        Text(_t('Cihazdaki program: ${widget.programName}',
            'Device program: ${widget.programName}'),
            style: Theme.of(context).textTheme.titleMedium),
        const SizedBox(height: 16),
        InputDecorator(
          decoration: InputDecoration(labelText: _t('Alan sayısı', 'Field count'),
              border: const OutlineInputBorder()),
          child: DropdownButtonHideUnderline(child: DropdownButton<int>(
            value: _layout, isExpanded: true, isDense: true,
            items: [for (var i = 1; i <= 4; i++)
              DropdownMenuItem(value: i, child: Text('$i'))],
            onChanged: (v) {
              if (v != null) setState(() => _layout = v);
            },
          )),
        ),
        const SizedBox(height: 12),
        for (var i = 0; i < _layout; i++) _fieldCard(i),
        if (!_complete) Padding(
          padding: const EdgeInsets.symmetric(vertical: 8),
          child: Text(_t('Her alan için geçerli bir program kaynağı seçin.',
              'Select a valid program source for every field.'),
              style: TextStyle(color: Theme.of(context).colorScheme.error)),
        ),
        const SizedBox(height: 12),
        FilledButton.icon(
          onPressed: _complete ? () {
            final settings = widget.settings.withFields(
              [for (var i = 0; i < _layout; i++) _fields[i]!]);
            Navigator.of(context).pop(settings);
          } : null,
          icon: const Icon(Icons.check),
          label: Text(_t('Uygula', 'Apply')),
        ),
        Text(_t('Cihaza göndermek için Ekran Ayarları sayfasında Kaydet seçin.',
            'Choose Save on Display Settings to send the changes to the device.')),
      ]),
    )),
  );

  Widget _fieldCard(int index) {
    final f = _fields[index];
    final source = f == null ? null : DisplaySources.match(widget.sources, f);
    final valid = f != null && DisplaySources.valid(widget.sources, f);
    final value = f == null ? null : source?.valueFor(f.fieldId);
    final turkish = AppPreferences.instance.isTurkish;
    final subtitle = valid
        ? '${source!.label(turkish)}\n${turkish ? value!.tr : value!.en}'
        : _t('Kaynak seçilmeli', 'Source required');
    return Card(child: ListTile(
      onTap: () => _edit(index),
      leading: CircleAvatar(
        backgroundColor: f == null ? null : _rgb565(f.color),
        foregroundColor: f == null ? null : (_rgb565(f.color).computeLuminance() > .45
            ? Colors.black : Colors.white),
        child: Text('${index+1}'),
      ),
      title: Text(f == null || f.title.isEmpty
          ? _t('Alan ${index+1}', 'Field ${index+1}')
          : f.title),
      subtitle: Text(subtitle, style: valid ? null :
          TextStyle(color: Theme.of(context).colorScheme.error)),
      trailing: const Icon(Icons.edit_outlined),
      isThreeLine: valid,
    ));
  }
}

class _DisplayFieldPage extends StatefulWidget {
  final int index;
  final DisplayField? field;
  final List<DisplayActionSource> sources;

  const _DisplayFieldPage({required this.index,
      required this.field, required this.sources});

  @override
  State<_DisplayFieldPage> createState() => _DisplayFieldPageState();
}

class _DisplayFieldPageState extends State<_DisplayFieldPage> {
  final _form = GlobalKey<FormState>();
  final _title = TextEditingController();
  final _unit = TextEditingController();
  final _color = TextEditingController();
  DisplayActionSource? _source;
  DisplayValueSource? _value;
  int _format = 0, _decimals = 0, _font = 2;
  int get _colorValue => int.tryParse(_color.text, radix: 16) ?? -1;

  @override
  void initState() {
    super.initState();
    final f = widget.field;
    _title.text = f?.title ?? '';
    _unit.text = f?.unit ?? '';
    _color.text = (f?.color ?? 0x07e0).toRadixString(16).padLeft(4, '0').toUpperCase();
    _font = f?.fontSize ?? 2;
    if (f != null) {
      _source = DisplaySources.match(widget.sources, f);
      _value = _source?.valueFor(f.fieldId);
      if (_value != null) {
        _format = _value!.formats.contains(f.format) ? f.format : _value!.defaultFormat;
        _decimals = _format == 0 || _format == 4 ? 0 : f.decimals;
      }
    }
  }

  @override
  void dispose() {
    _title.dispose();
    _unit.dispose();
    _color.dispose();
    super.dispose();
  }

  void _selectValue(DisplayValueSource value) {
    _value = value;
    _format = value.defaultFormat;
    _decimals = _format == 3 ? 3 : _format == 1 || _format == 2 ? 1 : 0;
    if (_title.text.isEmpty) {
      final title = AppPreferences.instance.isTurkish
          ? value.defaultTitle : value.en.toUpperCase();
      _title.text = title.length <= 24 ? title : title.substring(0, 24);
    }
    _unit.text = value.unitFor(_format);
  }

  void _apply() {
    final source = _source, value = _value;
    if (source == null || value == null) return;
    final validForm = _form.currentState?.validate() ?? false;
    if (!validForm || !DisplayField.validText(_title.text, 24) ||
        !DisplayField.validText(_unit.text, 12) || _colorValue < 0 || _colorValue > 65535) {
      ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text(
          _t('Başlık, birim ve renk alanlarını kontrol edin.',
              'Check the title, unit and color fields.'))));
      return;
    }
    final field = DisplayField(
      rule: source.rule, action: source.action, actionType: source.type,
      fieldId: value.id, format: _format,
      decimals: _format == 0 || _format == 4 ? 0 : _decimals,
      fontSize: _font, color: _colorValue, title: _title.text, unit: _unit.text,
    );
    try {
      field.validate();
    } on FormatException {
      ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text(
          _t('Alan ayarları geçersiz.', 'Invalid field settings.'))));
      return;
    }
    Navigator.of(context).pop(field);
  }

  Widget _choice<T>(String title, T? value, List<DropdownMenuItem<T>> items,
      ValueChanged<T> change) => InputDecorator(
    decoration: InputDecoration(labelText: title, border: const OutlineInputBorder()),
    child: DropdownButtonHideUnderline(child: DropdownButton<T>(
      value: value, isExpanded: true, isDense: true,
      hint: Text(_t('Seçin', 'Select')),
      items: items, onChanged: (v) {
        if (v != null) setState(() => change(v));
      },
    )),
  );

  Widget _textField(String label, TextEditingController controller, int max) =>
      TextFormField(
        controller: controller, maxLength: max,
        decoration: InputDecoration(labelText: label, border: const OutlineInputBorder()),
        validator: (v) => DisplayField.validText(v ?? '', max) ? null :
            _t('Yalnız ASCII ve Türkçe karakterler (${max} karakter).',
                'ASCII and Turkish characters only (max $max).'),
      );

  String _formatName(int f) => switch (f) {
    0 => _value?.kind == DisplayValueKind.time ? _t('Milisaniye', 'Milliseconds') : _t('Tam sayı', 'Integer'),
    1 => _t('Saniye', 'Seconds'),
    2 => _t('Dakika', 'Minutes'),
    3 => _t('Saat', 'Hours'),
    4 => 'ON / OFF',
    _ => '',
  };

  @override
  Widget build(BuildContext context) {
    final turkish = AppPreferences.instance.isTurkish;
    final value = _value;
    final color = _colorValue;
    return Scaffold(
      appBar: AppBar(title: Text(_t('Alan ${widget.index+1}', 'Field ${widget.index+1}'))),
      body: Center(child: ConstrainedBox(constraints: const BoxConstraints(maxWidth: 500),
        child: Form(key: _form, child: ListView(
          padding: const EdgeInsets.all(16), children: [
            _choice<DisplayActionSource>(_t('Fonksiyon', 'Function'), _source,
                [for (final s in widget.sources)
                  DropdownMenuItem(value: s, child: Text(s.label(turkish),
                      maxLines: 1, overflow: TextOverflow.ellipsis))],
                (s) {
                  _source = s;
                  _selectValue(s.values.first);
                }),
            const SizedBox(height: 16),
            if (_source != null) ...[
              _choice<DisplayValueSource>(_t('Gösterilecek veri', 'Displayed value'), value,
                [for (final v in _source!.values)
                  DropdownMenuItem(value: v, child: Text(turkish ? v.tr : v.en,
                      maxLines: 1, overflow: TextOverflow.ellipsis))],
                _selectValue),
              const SizedBox(height: 16),
            ],
            _textField(_t('Başlık', 'Title'), _title, 24),
            _textField(_t('Birim', 'Unit'), _unit, 12),
            if (value != null) ...[
              _choice<int>(_t('Format', 'Format'), _format,
                  [for (final f in value.formats) DropdownMenuItem(value: f, child: Text(_formatName(f)))],
                  (f) {
                    _format = f;
                    _unit.text = value.unitFor(f);
                    _decimals = f == 0 || f == 4 ? 0 : f == 3 ? 3 : 1;
                  }),
              const SizedBox(height: 16),
              if (_format >= 1 && _format <= 3) ...[
                _choice<int>(_t('Ondalık basamak', 'Decimals'), _decimals,
                    [for (var n = 0; n <= 6; n++) DropdownMenuItem(value: n, child: Text('$n'))],
                    (n) => _decimals = n),
                const SizedBox(height: 16),
              ],
            ],
            _choice<int>(_t('Yazı boyutu', 'Font size'), _font,
                [DropdownMenuItem(value: 1, child: Text(_t('Küçük', 'Small'))),
                 DropdownMenuItem(value: 2, child: Text(_t('Orta', 'Medium'))),
                 DropdownMenuItem(value: 3, child: Text(_t('Büyük', 'Large')))],
                (f) => _font = f),
            const SizedBox(height: 16),
            Text(_t('Değer rengi', 'Value color'), style: Theme.of(context).textTheme.titleSmall),
            const SizedBox(height: 8),
            Wrap(spacing: 8, runSpacing: 8, children: [
              for (final c in const [0xffff, 0x07e0, 0xf800, 0x07ff, 0xffe0, 0x001f, 0xf81f, 0xfd20])
                Semantics(button: true, selected: color == c,
                  label: 'RGB565 ${c.toRadixString(16)}',
                  child: InkWell(
                    borderRadius: BorderRadius.circular(22),
                    onTap: () => setState(() => _color.text = c.toRadixString(16).padLeft(4, '0').toUpperCase()),
                    child: Container(
                      width: 42, height: 42,
                      decoration: BoxDecoration(color: _rgb565(c), shape: BoxShape.circle,
                        border: Border.all(color: Theme.of(context).colorScheme.outline)),
                      child: color == c ? Icon(Icons.check, color: _rgb565(c).computeLuminance() > .45
                          ? Colors.black : Colors.white) : null,
                    ),
                  )),
            ]),
            const SizedBox(height: 12),
            TextFormField(
              controller: _color,
              inputFormatters: [FilteringTextInputFormatter.allow(RegExp('[0-9a-fA-F]')),
                LengthLimitingTextInputFormatter(4)],
              decoration: InputDecoration(
                labelText: 'RGB565 (HEX)', prefixText: '0x',
                prefixIcon: color >= 0 && color <= 65535
                    ? Icon(Icons.circle, color: _rgb565(color)) : null,
                border: const OutlineInputBorder(),
              ),
              validator: (_) => color < 0 || color > 65535 ? _t('Geçersiz renk', 'Invalid color') : null,
              onChanged: (_) => setState(() {}),
            ),
            const SizedBox(height: 16),
            FilledButton(onPressed: _source == null || value == null ? null : _apply,
                child: Text(_t('Uygula', 'Apply'))),
          ],
        )),
      )),
    );
  }
}
