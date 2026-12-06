import 'dart:async';
import 'dart:typed_data';
import 'package:flutter/material.dart';
import 'package:flutter_libserialport/flutter_libserialport.dart';

class ModbusMasterPage extends StatefulWidget {
  const ModbusMasterPage({super.key});
  @override
  State<ModbusMasterPage> createState() => _ModbusMasterPageState();
}

class _ModbusMasterPageState extends State<ModbusMasterPage> {
  List<String> ports = SerialPort.availablePorts;
  String? selected;
  int baud = 9600, parity = SerialPortParity.none, stop = 1, fc = 3;
  final slave = TextEditingController(text: '1');
  final address = TextEditingController(text: '0');
  final quantity = TextEditingController(text: '4');
  final values = TextEditingController(text: '1');
  final interval = TextEditingController(text: '1000');
  SerialPort? port;
  SerialPortReader? reader;
  StreamSubscription<Uint8List>? sub;
  Timer? timer;
  Completer<List<int>>? pending;
  final rx = <int>[];
  bool busy = false, closing = false, dead = false, lynra = false, repeat = false, hex = false;
  String model = '', log = '', status = '';
  List<int> ins = [], outs = [], result = [];
  int ni = 0, nq = 0, resultAddress = 0;
  DateTime nextPoll = DateTime.now();
  bool get connected => port != null && !closing;
  void refresh() { if (mounted && !dead) setState(() {}); }
  void append(String s) { log += '$s\n'; if (log.length > 24000) log = log.substring(log.length - 24000); }
  String bytesHex(List<int> b) => b.map((v) => v.toRadixString(16).padLeft(2,'0').toUpperCase()).join(' ');
  int crc(List<int> b) { int c = 0xffff; for (final v in b) { c ^= v; for (int i=0;i<8;i++) { c = (c >> 1) ^ ((c & 1) != 0 ? 0xa001 : 0); } } return c; }
  List<int> word(int n) => [n >> 8, n & 255];
  int number(String s, {bool addressMode = false}) { s=s.trim(); return s.toLowerCase().startsWith('0x') ? int.parse(s.substring(2),radix:16) : int.parse(s,radix:addressMode && hex ? 16 : 10); }
  void receive(Uint8List b) {
    final p = pending; if (p == null || p.isCompleted) return;
    rx.addAll(b); if (rx.length > 256) { p.completeError(StateError('RX overflow')); return; }
    if (rx.length < 2) return;
    final f = rx[1];
    int length;
    if ((f & 128) != 0) { length = 5; }
    else if (f >= 1 && f <= 4) { if (rx.length < 3) return; length = rx[2]+5; }
    else if ([5,6,15,16].contains(f)) { length = 8; }
    else { p.completeError(StateError('Invalid response FC')); return; }
    if (rx.length >= length) { if (rx.length != length) { p.completeError(StateError('Unexpected RX length')); } else { p.complete(List<int>.of(rx)); } }
  }
  Future<List<int>> request(int f, int a, int n, List<int> v, {bool quiet = false}) async {
    final p = port; if (p == null || closing || dead || pending != null) throw StateError('Port unavailable');
    final id = number(slave.text); if (id < 1 || id > 247 || a < 0 || a > 65535 || n < 1 || a+n > 65536) throw FormatException('Address / slave / quantity');
    final body = <int>[id,f,...word(a)];
    if (f <= 4) { if (n > (f <= 2 ? 2000 : 125)) throw FormatException('Quantity'); body.addAll(word(n)); }
    else {
      if (v.length != n || v.any((x)=>x<0 || x>(f==5 || f==15 ? 1 : 65535))) throw FormatException('Write values');
      if (f==5 || f==6) { if(n!=1) throw FormatException('Single write'); body.addAll(word(f==5 ? (v.first==1 ? 0xff00 : 0) : v.first)); }
      else { if(n>(f==15 ? 1968 : 123)) throw FormatException('Quantity'); final data=<int>[]; if(f==15) { for(int i=0;i<n;i+=8) { int x=0; for(int j=0;j<8 && i+j<n;j++) { x|=v[i+j]<<j; } data.add(x); } } else { for(final x in v) { data.addAll(word(x)); } } body.addAll([...word(n),data.length,...data]); }
    }
    final c=crc(body); final frame=Uint8List.fromList([...body,c&255,c>>8]);
    // Conservative RTU inter-frame gap, including low baud rates.
    await Future<void>.delayed(Duration(milliseconds: (44000/baud).ceil()+30));
    if (!identical(port,p) || closing || dead) throw StateError('Disconnected');
    final reply=Completer<List<int>>(); pending=reply; rx.clear();
    final future=reply.future.timeout(const Duration(seconds:3));
    // Attach error handler immediately, including synchronous write failures.
    unawaited(future.then<void>((_) {}, onError: (Object _) {}));
    try {
      append('TX: ${bytesHex(frame)}');
      int sent=0; final watch=Stopwatch()..start();
      while(sent<frame.length && watch.elapsedMilliseconds<500) { final k=p.write(Uint8List.sublistView(frame,sent),timeout:50); if(k<0) throw StateError('Serial write'); sent+=k; }
      if(sent!=frame.length) throw StateError('Incomplete write');
      final r=await future; append('RX: ${bytesHex(r)}');
      if(r[0]!=id || crc(r.sublist(0,r.length-2))!=(r[r.length-2]|(r.last<<8))) throw StateError('Slave ID / CRC error');
      if(r[1]==(f|128)) throw StateError('Modbus exception ${r[2]}: ${switch(r[2]) {1=>'Illegal function',2=>'Illegal address',3=>'Illegal value',4=>'Device failure',_=>'Other'}}');
      if(r[1]!=f) throw StateError('FC mismatch');
      if(f<=4) { final count=f<=2 ? (n+7)~/8 : n*2; if(r[2]!=count || r.length!=count+5) throw StateError('Byte count mismatch'); return List.generate(n,(i)=>f<=2 ? (r[3+i~/8]>>(i%8))&1 : (r[3+i*2]<<8)|r[4+i*2]); }
      final expected=f==5 || f==6 ? body.sublist(2,6) : [...word(a),...word(n)];
      for(int i=0;i<4;i++) { if(r[i+2]!=expected[i]) throw StateError('Write echo mismatch'); } return v;
    } catch (e) { if (rx.isNotEmpty) append('RX buffer: ${bytesHex(rx)}'); rethrow; } finally { if(!reply.isCompleted) reply.completeError(StateError('Request ended')); if(identical(pending,reply)) pending=null; rx.clear(); }
  }
  Future<void> run(Future<void> Function() action, {bool silent=false}) async {
    if(!connected || busy || dead) return; busy=true; if(!silent) refresh();
    try { await action(); if(!silent) status='OK'; } catch(e) { status='$e'; append('ERROR: $e'); if(silent) { ins=[]; outs=[]; } } finally { busy=false; refresh(); }
  }
  String asciiWords(List<int> r) => String.fromCharCodes(r.expand((x)=>[x>>8,x&255]).takeWhile((x)=>x!=0)).trim();
  Future<void> identify() async { final r=await request(3,0,42,[]); final m=asciiWords(r.sublist(0,8)); if(!m.startsWith('LC-') || r[40]>32 || r[41]>32) throw StateError('LynraControl model not recognized'); model='$m | SN: ${asciiWords(r.sublist(8,24))} | FW: ${asciiWords(r.sublist(24,32))} | HW: ${asciiWords(r.sublist(32,40))}'; ni=r[40]; nq=r[41]; await readIo(); }
  Future<void> readIo() async { if(ni>0) ins=await request(2,0,ni,[],quiet:true); if(nq>0) outs=await request(1,0,nq,[],quiet:true); }
  Future<void> generic() async { final f=fc; final a=number(address.text,addressMode:true); final n=f==5 || f==6 ? 1 : number(quantity.text); final v=f<=4 ? <int>[] : values.text.trim().split(RegExp(r'[,;\s]+')).map((s)=>number(s)).toList(); final r=await request(f,a,n,v); resultAddress=a; result=r; }
  void tick() { if(!connected || busy || dead) return; if(repeat && fc<=4 && !DateTime.now().isBefore(nextPoll)) { final ms=int.tryParse(interval.text)??1000; nextPoll=DateTime.now().add(Duration(milliseconds:ms.clamp(250,60000).toInt())); unawaited(run(() async { await generic(); if(lynra && model.isNotEmpty) await readIo(); })); } else if(lynra && model.isNotEmpty) { unawaited(run(readIo,silent:true)); } }
  Future<void> connect() async { if(selected==null || connected || closing) return; final p=SerialPort(selected!); try { if(!p.openReadWrite()) throw StateError('${SerialPort.lastError}'); final c=p.config; c.baudRate=baud; c.bits=8; c.parity=parity; c.stopBits=stop; c.setFlowControl(SerialPortFlowControl.none); p.config=c; port=p; reader=SerialPortReader(p); sub=reader!.stream.listen(receive,onError:(Object e){ final r=pending; if(r!=null && !r.isCompleted) r.completeError(e); status='$e'; refresh(); }); timer=Timer.periodic(const Duration(seconds:1),(_)=>tick()); status='Connected'; refresh(); if(lynra) await run(identify); } catch(e) { if(identical(port,p)) { await disconnect(); } else { if(p.isOpen) p.close(); p.dispose(); } status='$e'; refresh(); } }
  Future<void> disconnect() async { if(closing) return; closing=true; timer?.cancel(); repeat=false; final p=pending; if(p!=null && !p.isCompleted) p.completeError(StateError('Disconnected')); final s=sub; final r=reader; final serial=port; port=null; sub=null; reader=null; model=''; ins=[]; outs=[]; ni=nq=0; refresh(); try { await s?.cancel(); r?.close(); if(serial!=null) { if(serial.isOpen) serial.close(); serial.dispose(); } } finally { closing=false; refresh(); } }
  @override void dispose() { dead=true; unawaited(disconnect()); for(final c in [slave,address,quantity,values,interval]) { c.dispose(); } super.dispose(); }
  Widget field(String label,TextEditingController c,{bool enabled=true})=>SizedBox(width:150,child:TextField(controller:c,enabled:enabled,decoration:InputDecoration(labelText:label)));
  Widget dropdown<T>(String label,T? value,List<T> items,ValueChanged<T?>? change,{String Function(T)? name})=>SizedBox(width:150,child:DropdownButtonFormField<T>(value:value,decoration:InputDecoration(labelText:label),items:items.map((x)=>DropdownMenuItem<T>(value:x,child:Text(name?.call(x)??'$x'))).toList(),onChanged:change));
  Widget signals(String prefix,List<int> data,int count)=>Wrap(spacing:8,runSpacing:8,children:List.generate(count,(i){ final known=i<data.length; final on=known && data[i]==1; return FilterChip(label:Text('$prefix${i+1} ${known?(on?'ON':'OFF'):'—'}'),selected:on,onSelected:connected && !busy && known ? (v)=>run(() async { await request(prefix=='I'?6:5,prefix=='I'?256+i:i,1,[v?1:0]); await readIo(); }):null); }));
  @override Widget build(BuildContext context) { final ready=connected&&!busy; return Scaffold(appBar:AppBar(title:const Text('Modbus RTU Master')),body:ListView(padding:const EdgeInsets.all(16),children:[
    Wrap(spacing:12,runSpacing:8,crossAxisAlignment:WrapCrossAlignment.center,children:[dropdown<String>('COM',selected,ports,connected||closing?null:(v)=>setState(()=>selected=v)),IconButton(onPressed:connected||closing?null:()=>setState((){ports=SerialPort.availablePorts;if(!ports.contains(selected))selected=null;}),icon:const Icon(Icons.refresh)),dropdown<int>('Baud',baud,[1200,2400,4800,9600,19200,38400,57600,115200],connected?null:(v)=>setState(()=>baud=v!)),dropdown<int>('Parity',parity,[SerialPortParity.none,SerialPortParity.even,SerialPortParity.odd],connected?null:(v)=>setState(()=>parity=v!),name:(v)=>v==SerialPortParity.none?'None':v==SerialPortParity.even?'Even':'Odd'),dropdown<int>('Stop',stop,[1,2],connected?null:(v)=>setState(()=>stop=v!)),field('Slave ID',slave,enabled:!connected&&!closing),FilledButton(onPressed:closing?null:connected?disconnect:connect,child:Text(connected?'Disconnect':'Connect'))]),
    Text(status),const Divider(),SwitchListTile(title:const Text('LynraControl I/O'),value:lynra,onChanged:busy?null:(v){setState((){lynra=v;if(!v){model='';ins=[];outs=[];ni=nq=0;}});if(v&&connected)unawaited(run(identify));}),
    if(lynra)...[Text(model.isEmpty?'Device Info bekleniyor':model),Align(alignment:Alignment.centerLeft,child:OutlinedButton(onPressed:ready?()=>run(identify):null,child:const Text('Device Info'))),const Text('Girişler'),signals('I',ins,ni),const SizedBox(height:12),const Text('Çıkışlar'),signals('Q',outs,nq)],
    const Divider(),const Text('Genel amaçlı Modbus'),Wrap(spacing:12,runSpacing:8,crossAxisAlignment:WrapCrossAlignment.center,children:[dropdown<int>('FC',fc,[1,2,3,4,5,6,15,16],busy?null:(v)=>setState((){fc=v!;repeat=false;})),field(hex?'Adres (HEX)':'Adres (DEC)',address,enabled:!busy),FilterChip(label:const Text('HEX adres'),selected:hex,onSelected:busy?null:(v)=>setState((){try{final a=number(address.text,addressMode:true);address.text=v?a.toRadixString(16).toUpperCase():'$a';}catch(_){}hex=v;})),if(fc!=5&&fc!=6)field('Adet',quantity,enabled:!busy),if(fc>4)field('Değerler',values,enabled:!busy),FilledButton(onPressed:ready?()=>run(generic):null,child:Text(fc<=4?'Oku':'Yaz')),if(fc<=4)...[field('Periyot (ms)',interval),FilterChip(label:const Text('Periyodik okuma'),selected:repeat,onSelected:connected?(v)=>setState(()=>repeat=v):null)]]),
    if(result.isNotEmpty) SizedBox(height:220,child:ListView.builder(itemCount:result.length,itemBuilder:(_,i){final v=result[i];final chars=[v>>8,v&255].map((x)=>x>=32&&x<=126?String.fromCharCode(x):'.').join();return Text('${resultAddress+i}    DEC $v    HEX ${v.toRadixString(16).padLeft(4,'0').toUpperCase()}    ASCII $chars');})),
    const Divider(),Row(children:[const Text('TX / RX HEX'),const Spacer(),TextButton(onPressed:()=>setState(()=>log=''),child:const Text('Temizle'))]),SizedBox(height:200,child:SingleChildScrollView(reverse:true,child:SelectableText(log,style:const TextStyle(fontFamily:'monospace'))))])); }
}
