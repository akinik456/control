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
  static List<int> sign(String id, String code, ProductionProfile profile, {int? productionTime}) {
    if (!RegExp(r'^[A-F0-9]{12}$').hasMatch(id) || !RegExp(r'^[A-F0-9]{32}$').hasMatch(code)) throw StateError('Geçersiz üretim bilgisi.');
    final key = jsonDecode(File(r'C:\LynraKeys\Production\private_key.json').readAsStringSync()) as Map<String, dynamic>;
    final domain = ECDomainParameters('prime256v1');
    final d = BigInt.parse(key['d'] as String, radix: 16);
    if (d <= BigInt.zero || d >= domain.n) throw StateError('Geçersiz üretim anahtarı.');
    final q = (domain.G * d)!;
    if (q.x!.toBigInteger()!.toRadixString(16).padLeft(64, '0') != 'd50ffff6634f8e208bb7900ef1e54ade8b2b221e2c6b98e7a00c45ecce951218' || q.y!.toBigInteger()!.toRadixString(16).padLeft(64, '0') != 'b1143666801ed91404481823c5881c7a99850f3242036e27cadc6ff557f39233') throw StateError('Üretim anahtarı firmware ile uyuşmuyor.');
    final signer = ECDSASigner(SHA256Digest(), HMac(SHA256Digest(), 64));
    signer.init(true, PrivateKeyParameter<ECPrivateKey>(ECPrivateKey(d, domain)));
    final body = profile.encode(code, productionTime ?? DateTime.now().millisecondsSinceEpoch ~/ 1000);
    final sig = signer.generateSignature(Uint8List.fromList([...utf8.encode('LYNRACONTROL|PRODUCTION|$id|'), ...body])) as ECSignature;
    List<int> bytes(BigInt v) => List.generate(32, (i) => ((v >> (8 * (31-i))) & BigInt.from(255)).toInt());
    return [...body, ...bytes(sig.r), ...bytes(sig.s)];
  }
}

class ProductionProfile {
  final String model, pcbId, pcbRevision;
  final int hardwareProfile;
  final List<int> capabilities;
  ProductionProfile(this.model, this.pcbId, this.pcbRevision,
      this.hardwareProfile, List<int> capabilities)
      : capabilities = List.unmodifiable(capabilities) {
    final pattern = RegExp(r'^[A-Za-z0-9_.-]+$');
    for (final entry in [MapEntry(model, 64), MapEntry(pcbId, 32), MapEntry(pcbRevision, 16)]) {
      if (!pattern.hasMatch(entry.key) || entry.key.length > entry.value) {
        throw FormatException('Geçersiz kimlik alanı: ${entry.key}');
      }
    }
    if (hardwareProfile < 1 || hardwareProfile > 0xffffffff ||
        this.capabilities.length != 9) throw FormatException('Geçersiz profil');
    for (var i = 0; i < 9; i++) {
      final max = i < 2 ? 32 : (i >= 6 ? 1 : 255);
      if (this.capabilities[i] < 0 || this.capabilities[i] > max) {
        throw FormatException('Geçersiz yetenek: ${i+1}');
      }
    }
  }
  Map<String, dynamic> toJson() => {'model': model, 'pcbId': pcbId,
    'pcbRevision': pcbRevision, 'hardwareProfile': hardwareProfile,
    'capabilities': capabilities};
  factory ProductionProfile.fromJson(Map<String, dynamic> j) => ProductionProfile(
    j['model'] as String, j['pcbId'] as String, j['pcbRevision'] as String,
    j['hardwareProfile'] as int, List<int>.from(j['capabilities'] as List));
  List<int> encode(String code, int timestamp) {
    if (!RegExp(r'^[A-F0-9]{32}$').hasMatch(code) || timestamp < 1 || timestamp > 0xffffffff) {
      throw FormatException('Geçersiz üretim bilgisi');
    }
    List<int> le(int v, int n) => List.generate(n, (i) => (v >> (8*i)) & 255);
    final body = <int>[1, 0, ...List.generate(16, (i) => int.parse(code.substring(i*2,i*2+2), radix:16))];
    void tlv(int type, List<int> value) => body.addAll([...le(type,2), ...le(value.length,2), ...value]);
    for (var i=0; i<9; i++) { tlv(i+1, [capabilities[i]]); }
    tlv(0x100, ascii.encode(model));
    tlv(0x101, ascii.encode(pcbId));
    tlv(0x102, ascii.encode(pcbRevision));
    tlv(0x103, le(hardwareProfile,4));
    tlv(0x104, le(timestamp,4));
    if (body.length + 64 > 512) throw FormatException('Üretim kaydı çok uzun');
    return body;
  }
}
