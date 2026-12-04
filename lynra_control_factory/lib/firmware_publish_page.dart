import 'dart:convert';
import 'package:flutter/material.dart';
import 'package:firebase_auth/firebase_auth.dart';
import 'package:file_selector/file_selector.dart';
import 'package:http/http.dart' as http;
import 'services/firmware_signing_service.dart';

class FirmwarePublishPage extends StatefulWidget {
  const FirmwarePublishPage({super.key});
  @override
  State<FirmwarePublishPage> createState() => _FirmwarePublishPageState();
}
class _FirmwarePublishPageState extends State<FirmwarePublishPage> {
  final _model = TextEditingController(text:'LC-44');
  final _hardware = TextEditingController(text:'PROTO');
  final _version = TextEditingController();
  String _target = 'ESP32';
  XFile? _file;
  bool _busy = false;
  String _status = '';
  @override
  void dispose(){_model.dispose();_hardware.dispose();_version.dispose();super.dispose();}
  Future<void> _select() async {
    try {
      final f = await openFile(acceptedTypeGroups:[const XTypeGroup(label:'Firmware',extensions:['bin'])]);
      if(mounted && f!=null) setState((){_file=f;_status='';});
    } catch(e){if(mounted)setState(()=>_status='Dosya seçme hatası: $e');}
  }
  Future<void> _publish() async {
    final f=_file;
    if(_busy||f==null)return;
    final model=_model.text.trim(), hw=_hardware.text.trim(), version=_version.text.trim(), target=_target;
    setState((){_busy=true;_status='Firmware imzalanıyor...';});
    try {
      if(await f.length()>4194304) throw StateError('Firmware çok büyük.');
      final image=await f.readAsBytes();
      final manifest=FirmwareSigningService.sign(image,model:model,target:target,hardwareVersion:hw,version:version);
      if(!mounted)return;
      final confirmed=await showDialog<bool>(context:context,builder:(ctx)=>AlertDialog(title:const Text('Firmware yayınlansın mı?'),content:Text('$model / $target / $hw\nVersiyon: $version\n${image.length} bayt\nYayınlanan versiyonun içeriği değiştirilemez.'),actions:[TextButton(onPressed:()=>Navigator.pop(ctx,false),child:const Text('İptal')),FilledButton(onPressed:()=>Navigator.pop(ctx,true),child:const Text('Yayınla'))]));
      if(confirmed!=true||!mounted){if(mounted)setState(()=>_status='İptal edildi.');return;}
      final token=await FirebaseAuth.instance.currentUser?.getIdToken();
      if(token==null)throw StateError('Oturum gerekli.');
      if(mounted)setState(()=>_status='Storage ve katalog kaydı hazırlanıyor...');
      final r=await http.post(Uri.parse('https://europe-west1-lynracontrol.cloudfunctions.net/publishFirmware'),headers:{'Authorization':'Bearer $token','Content-Type':'application/json'},body:jsonEncode({'image':base64Encode(image),'manifest':base64Encode(manifest)})).timeout(const Duration(seconds:150));
      final data=jsonDecode(r.body);
      if(r.statusCode!=200||data['ok']!=true)throw StateError('${r.statusCode}: ${data['error']}');
      if(mounted)setState(()=>_status=data['alreadyPublished']==true?'Bu firmware zaten yayınlanmış.':'Firmware yayınlandı. Katalog: ${data['firmwareId']}');
    }catch(e){if(mounted)setState(()=>_status='Hata: $e');}
    finally{if(mounted)setState(()=>_busy=false);}
  }
  @override
  Widget build(BuildContext context)=>Scaffold(appBar:AppBar(title:const Text('Firmware Yayınlama')),body:Center(child:SingleChildScrollView(padding:const EdgeInsets.all(20),child:SizedBox(width:520,child:Column(crossAxisAlignment:CrossAxisAlignment.stretch,children:[
    TextField(controller:_model,enabled:!_busy,decoration:const InputDecoration(labelText:'Model')),
    DropdownButton<String>(value:_target,items:const [DropdownMenuItem(value:'ESP32',child:Text('ESP32')),DropdownMenuItem(value:'ESP32-S3',child:Text('ESP32-S3'))],onChanged:_busy?null:(v)=>setState(()=>_target=v!)),
    TextField(controller:_hardware,enabled:!_busy,decoration:const InputDecoration(labelText:'Donanım versiyonu')),
    TextField(controller:_version,enabled:!_busy,decoration:const InputDecoration(labelText:'Firmware versiyonu',hintText:'0.2.0')),
    const SizedBox(height:16),OutlinedButton(onPressed:_busy?null:_select,child:const Text('BIN dosyası seç')),Text(_file?.name??'Dosya seçilmedi'),
    const SizedBox(height:12),FilledButton(onPressed:_busy||_file==null?null:_publish,child:const Text('İmzala ve Yayınla')),
    if(_busy)const LinearProgressIndicator(),SelectableText(_status),
    const Text('Versiyon, model ve donanım bilgilerini derlenen firmware ile eşleştirin.'),
  ])))));
}
