import 'package:flutter/material.dart';
import '../models/rtc_condition.dart';

/// Edits an isolated draft. Back/cancel leaves the original rule untouched.
class RtcConditionEditorPage extends StatefulWidget {
  const RtcConditionEditorPage({super.key, required this.type, this.original});
  final RtcConditionType type;
  final RtcCondition? original;
  @override
  State<RtcConditionEditorPage> createState() => _RtcConditionEditorPageState();
}

class _RtcConditionEditorPageState extends State<RtcConditionEditorPage> {
  late int _days, _startSecond, _endSecond;
  late RtcCalendarMode _mode;
  late RtcDate _startDate, _endDate;
  late RtcEndpoint _start, _end;
  String? _error;
  @override
  void initState() {
    super.initState();
    final o = widget.original;
    final now = DateTime.now();
    _days = o?.weekdays ?? 127;
    _startSecond = o?.startSecond ?? 28800;
    _endSecond = o?.endSecond ?? 64800;
    _mode = o?.mode ?? RtcCalendarMode.once;
    _startDate = o?.startDate ?? RtcDate(now.year.clamp(2000,2099).toInt(),now.month,now.day);
    _endDate = o?.endDate ?? _startDate;
    _start = o?.start ?? const RtcEndpoint(RtcReference.sunset,0);
    _end = o?.end ?? const RtcEndpoint(RtcReference.sunrise,0);
  }
  void _change(VoidCallback action) => setState(() { action(); _error = null; });
  String get _title => switch(widget.type) {
    RtcConditionType.weekly => 'Haftalık Zaman',
    RtcConditionType.calendar => 'Takvim',
    RtcConditionType.astronomical => 'Astronomik Zaman',
  };

  Future<int?> _pickTime(int current) async {
    final t = current == 86400 ? 0 : current;
    final picked = await showTimePicker(
      context: context,
      initialTime: TimeOfDay(hour: t ~/ 3600, minute: t ~/ 60 % 60),
      builder: (context, child) => MediaQuery(
        data: MediaQuery.of(context).copyWith(alwaysUse24HourFormat: true),
        child: child!,
      ),
    );
    if (picked == null) return null;
    return picked.hour * 3600 + picked.minute * 60;
  }

  Widget _dayPicker() => Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
    Row(children: [
      const Expanded(child: Text('Günler', style: TextStyle(fontWeight: FontWeight.bold))),
      TextButton(onPressed: () => _change(() => _days = _days == 127 ? 0 : 127),
        child: Text(_days == 127 ? 'Tümünü kaldır' : 'Her gün')),
    ]),
    Wrap(spacing: 6, runSpacing: 4, children: [
      for (var i=0; i<7; ++i) FilterChip(
        label: Text(RtcCondition.dayNames[i]),
        selected: (_days & (1 << i)) != 0,
        onSelected: (v) => _change(() => _days = v ? _days | (1 << i) : _days & ~(1 << i)),
      ),
    ]),
  ]);

  Widget _timeRow(String label, int value, ValueChanged<int> onChanged, {bool end=false}) =>
    Row(children: [
      Expanded(child: Text(label)),
      OutlinedButton.icon(icon: const Icon(Icons.schedule), label: Text(rtcTimeText(value)),
        onPressed: () async {
          final v = await _pickTime(value);
          if (mounted && v != null) _change(() => onChanged(v));
        }),
      if (end) IconButton(
        tooltip: 'Gün sonu (24:00)',
        icon: const Icon(Icons.nights_stay_outlined),
        onPressed: () => _change(() => onChanged(86400)),
      ),
    ]);

  Widget _weekly() => Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
    _dayPicker(),
    const SizedBox(height: 12),
    _timeRow('Başlangıç', _startSecond, (v) => _startSecond=v),
    _timeRow('Bitiş', _endSecond, (v) => _endSecond=v, end:true),
    Text(_startSecond > _endSecond
        ? 'Bitiş, ertesi gün gerçekleşir.' : 'Tam gün için 00:00–24:00 seçin.'),
  ]);

  void _setMode(RtcCalendarMode mode) => _change(() {
    _mode = mode;
    if (mode == RtcCalendarMode.once) {
      final now = DateTime.now();
      _startDate = RtcDate(now.year.clamp(2000,2099).toInt(),now.month,now.day);
      _endDate = _startDate;
    } else if (mode == RtcCalendarMode.monthly) {
      _startDate = RtcDate(2000,1,_startDate.day);
      _endDate = RtcDate(2000,1,_endDate.day);
    } else {
      _startDate = RtcDate(2000,_startDate.month,_startDate.day);
      _endDate = RtcDate(2000,_endDate.month,_endDate.day);
    }
  });
  static const _months = ['Ocak','Şubat','Mart','Nisan','Mayıs','Haziran','Temmuz','Ağustos','Eylül','Ekim','Kasım','Aralık'];

  Widget _dateRow(String label, RtcDate value, ValueChanged<RtcDate> setValue) {
    if (_mode == RtcCalendarMode.once) {
      return Row(children: [
        Expanded(child: Text(label)),
        OutlinedButton.icon(icon: const Icon(Icons.calendar_month),
          label: Text(value.text(_mode)),
          onPressed: () async {
            final date = await showDatePicker(context: context,
              initialDate: DateTime(value.year,value.month,value.day),
              firstDate: DateTime(2000), lastDate: DateTime(2099,12,31));
            if (date != null && mounted) _change(() => setValue(RtcDate(date.year,date.month,date.day)));
          }),
      ]);
    }
    final maxDay = _mode == RtcCalendarMode.monthly ? 31 : RtcDate.daysInMonth(2000,value.month);
    return Padding(padding: const EdgeInsets.symmetric(vertical: 6), child:
      Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        Text(label),
        Row(children: [
          if (_mode == RtcCalendarMode.yearly) ...[
            Expanded(child: DropdownButton<int>(isExpanded: true, value: value.month,
              items: [for(var i=1;i<=12;i++) DropdownMenuItem(value:i,child: Text(_months[i-1]))],
              onChanged: (m) { if(m!=null) _change(() => setValue(RtcDate(2000,m,
                value.day.clamp(1,RtcDate.daysInMonth(2000,m)).toInt()))); })),
            const SizedBox(width: 12),
          ],
          Expanded(child: DropdownButton<int>(isExpanded:true, value:value.day.clamp(1,maxDay).toInt(),
            items: [for(var i=1;i<=maxDay;i++) DropdownMenuItem(value:i,child: Text('$i'))],
            onChanged:(d) {if(d!=null) _change(() => setValue(RtcDate(2000,value.month,d)));})),
        ]),
      ]),
    );
  }
  Widget _calendar() => Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
    DropdownButton<RtcCalendarMode>(isExpanded:true, value:_mode,
      items: const [
        DropdownMenuItem(value:RtcCalendarMode.once,child:Text('Tek sefer')),
        DropdownMenuItem(value:RtcCalendarMode.monthly,child:Text('Her ay')),
        DropdownMenuItem(value:RtcCalendarMode.yearly,child:Text('Her yıl')),
      ], onChanged:(v){if(v!=null) _setMode(v);}),
    _dateRow('Başlangıç tarihi',_startDate,(v)=>_startDate=v),
    _dateRow('Bitiş tarihi',_endDate,(v)=>_endDate=v),
    if (_mode != RtcCalendarMode.once)
      const Text('Bitiş günü dahildir. Kısa aylarda ayın son günü kullanılır.'),
  ]);

  Future<int?> _offset(int current) async {
    var minutes = (current.abs() ~/ 60).toString();
    var before = current < 0;
    final form = GlobalKey<FormState>();
    final result = await showDialog<int>(context: context, builder: (ctx) =>
      StatefulBuilder(builder: (ctx, setLocal) => AlertDialog(
        title: const Text('Zaman farkı'),
        content: Form(key: form, child: Column(mainAxisSize:MainAxisSize.min,children:[
          DropdownButton<bool>(isExpanded:true,value:before,
            items:const [DropdownMenuItem(value:true,child:Text('Önce')),
                         DropdownMenuItem(value:false,child:Text('Sonra'))],
            onChanged:(v){if(v!=null)setLocal(()=>before=v);}),
          TextFormField(initialValue:minutes,onChanged:(v)=>minutes=v,keyboardType:TextInputType.number,
            decoration:const InputDecoration(labelText:'Dakika',helperText:'0 = tam zamanında'),
            validator:(text){final n=int.tryParse(text??'');return n==null||n<0||n>599?'0–599 dakika girin':null;}),
        ])),
        actions:[
          TextButton(onPressed:()=>Navigator.pop(ctx),child:const Text('Vazgeç')),
          FilledButton(onPressed:(){if(form.currentState!.validate()) {
            Navigator.pop(ctx,int.parse(minutes)*60*(before?-1:1));
          }},child:const Text('Tamam')),
        ],
      )));
    return result;
  }

  Widget _endpointRow(String label, RtcEndpoint value, ValueChanged<RtcEndpoint> setValue,{bool end=false}) =>
    Card(child: Padding(padding:const EdgeInsets.all(12),
      child:Column(crossAxisAlignment:CrossAxisAlignment.stretch,children:[
        Text(label,style:const TextStyle(fontWeight:FontWeight.bold)),
        DropdownButton<RtcReference>(value:value.reference,isExpanded:true,
          items:const [
            DropdownMenuItem(value:RtcReference.sunrise,child:Text('Gün doğumu')),
            DropdownMenuItem(value:RtcReference.sunset,child:Text('Gün batımı')),
            DropdownMenuItem(value:RtcReference.fixed,child:Text('Sabit saat')),
          ],
          onChanged:(v){if(v!=null&&v!=value.reference) _change(()=>setValue(
            RtcEndpoint(v,v==RtcReference.fixed?(end?64800:28800):0)));}),
        if(value.reference==RtcReference.fixed) _timeRow('Saat',value.seconds,
          (v)=>setValue(RtcEndpoint(value.reference,v)),end:end)
        else OutlinedButton.icon(icon:const Icon(Icons.more_time),
          label:Text(value.seconds==0?'Tam zamanında':
            '${(value.seconds.abs()~/60)} dk${value.seconds.abs()%60==0?'':' ${value.seconds.abs()%60} sn'} ${value.seconds<0?'önce':'sonra'}'),
          onPressed:() async {final v=await _offset(value.seconds);
            if(mounted&&v!=null)_change(()=>setValue(RtcEndpoint(value.reference,v)));}),
      ]),
    ));
  Widget _astronomical() => Column(crossAxisAlignment:CrossAxisAlignment.stretch,children:[
    _dayPicker(),const SizedBox(height:12),
    _endpointRow('Başlangıç',_start,(v)=>_start=v),
    _endpointRow('Bitiş',_end,(v)=>_end=v,end:true),
    const Text('Gün doğumu ve batımı cihazın konumuna göre otomatik hesaplanır.'),
  ]);

  void _apply() {
    try {
      final RtcCondition result = switch(widget.type) {
        RtcConditionType.weekly => RtcCondition.weekly(_days,_startSecond,_endSecond),
        RtcConditionType.calendar => RtcCondition.calendar(_mode,_startDate,_endDate),
        RtcConditionType.astronomical => RtcCondition.astronomical(_days,_start,_end),
      };
      Navigator.pop(context,result);
    } catch(e) {
      setState(()=>_error = _days == 0 && widget.type != RtcConditionType.calendar
          ? 'En az bir gün seçin.'
          : e is FormatException ? e.message : 'Zaman koşulunu kontrol edin.');
    }
  }
  @override
  Widget build(BuildContext context) => Scaffold(
    appBar:AppBar(title:Text(_title)),
    body:Center(child:ConstrainedBox(constraints:const BoxConstraints(maxWidth:500),
      child:ListView(padding:const EdgeInsets.all(16),children:[
        switch(widget.type) {
          RtcConditionType.weekly => _weekly(),
          RtcConditionType.calendar => _calendar(),
          RtcConditionType.astronomical => _astronomical(),
        },
        if(_error!=null) Padding(padding:const EdgeInsets.symmetric(vertical:8),
          child:Text(_error!,style:TextStyle(color:Theme.of(context).colorScheme.error))),
        const SizedBox(height:16),
        FilledButton.icon(onPressed:_apply,icon:const Icon(Icons.check),label:const Text('Uygula')),
      ]))),
  );
}
