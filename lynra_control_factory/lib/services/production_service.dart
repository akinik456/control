import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';
import 'package:firebase_auth/firebase_auth.dart';
import 'package:http/http.dart' as http;
import 'package:pointycastle/export.dart';

class ProductionService {
  static Future<Map<String, dynamic>> call(String action, Map<String, String> body) async {
    final token = await FirebaseAuth.instance.currentUser?.getIdToken();
    if (token == null) throw StateError('Factory oturumu yok.');
    final response = await http.post(Uri.parse('https://europe-west1-lynracontrol.cloudfunctions.net/$action'), headers: {'Authorization': 'Bearer $token', 'Content-Type': 'application/json'}, body: jsonEncode(body)).timeout(const Duration(seconds: 40));
    if (response.statusCode != 200) throw StateError('$action HTTP ${response.statusCode}');
    final data = jsonDecode(response.body) as Map<String, dynamic>;
    if (data['ok'] != true || data['deviceId'] != body['deviceId']) throw StateError('Geçersiz sunucu cevabı.');
    return data;
  }
  static List<int> sign(String id, String code) {
    if (!RegExp(r'^[A-F0-9]{12}$').hasMatch(id) || !RegExp(r'^[A-F0-9]{32}$').hasMatch(code)) throw StateError('Geçersiz üretim bilgisi.');
    final key = jsonDecode(File(r'C:\LynraKeys\Production\private_key.json').readAsStringSync()) as Map<String, dynamic>;
    final domain = ECDomainParameters('prime256v1');
    final d = BigInt.parse(key['d'] as String, radix: 16);
    if (d <= BigInt.zero || d >= domain.n) throw StateError('Geçersiz üretim anahtarı.');
    final q = (domain.G * d)!;
    if (q.x!.toBigInteger()!.toRadixString(16).padLeft(64, '0') != 'd50ffff6634f8e208bb7900ef1e54ade8b2b221e2c6b98e7a00c45ecce951218' || q.y!.toBigInteger()!.toRadixString(16).padLeft(64, '0') != 'b1143666801ed91404481823c5881c7a99850f3242036e27cadc6ff557f39233') throw StateError('Üretim anahtarı firmware ile uyuşmuyor.');
    final signer = ECDSASigner(SHA256Digest(), HMac(SHA256Digest(), 64));
    signer.init(true, PrivateKeyParameter<ECPrivateKey>(ECPrivateKey(d, domain)));
    final sig = signer.generateSignature(Uint8List.fromList(utf8.encode('LYNRACONTROL|V1|$id|PRODUCTION|$code'))) as ECSignature;
    List<int> bytes(BigInt v) => List.generate(32, (i) => ((v >> (8 * (31-i))) & BigInt.from(255)).toInt());
    return [...List.generate(16, (i) => int.parse(code.substring(i*2,i*2+2), radix:16)), ...bytes(sig.r), ...bytes(sig.s)];
  }
}
