import 'dart:convert';
import 'dart:typed_data';
import 'package:pointycastle/export.dart';
import 'firmware_key_service.dart';

class FirmwareSigningService {
  static Uint8List sign(Uint8List image, {required String target, required List<int> hardwareProfiles,
      required String version}) {
    final parts = version.split('.');
    if (parts.length != 3 || parts.any((p) => !RegExp(r'^(0|[1-9][0-9]{0,2})$').hasMatch(p))) {
      throw FormatException('Invalid version');
    }
    final v = parts.map(int.parse).toList();
    if (v.every((n) => n == 0) || v.any((n) => n > 255)) throw FormatException('Invalid version');
    final targetId = {'ESP32': 1, 'ESP32-S3': 2}[target];
    if (targetId == null) throw FormatException('Invalid target');
    if (image.length < 24 || image.length > 0xffffffff || image[0] != 0xe9) {
      throw FormatException('Invalid ESP application image');
    }
    final chip = ByteData.sublistView(image).getUint16(12, Endian.little);
    if (chip != (targetId == 1 ? 0 : 9)) throw FormatException('Image target mismatch');
    final manifest = Uint8List(170);
    final data = ByteData.sublistView(manifest);
    data.setUint32(0, image.length, Endian.little);
    data.setUint32(4, (v[0] << 16) | (v[1] << 8) | v[2], Endian.little);
    manifest[8] = targetId;
    final profiles = [...hardwareProfiles]..sort();
    if (profiles.isEmpty || profiles.length > 16 || profiles.toSet().length != profiles.length ||
        profiles.any((id) => id <= 0 || id > 0xffffffff)) {
      throw FormatException('Invalid hardware profiles');
    }
    manifest[9] = profiles.length;
    for (var i = 0; i < profiles.length; i++) {
      data.setUint32(10 + 4*i, profiles[i], Endian.little);
    }
    manifest.setRange(74, 106, SHA256Digest().process(image));
    final keys = FirmwareKeyService.loadKeyPair();
    final q = keys.publicKey.Q!;
    if (q.x!.toBigInteger()!.toRadixString(16).padLeft(64,'0') != '9c83621bdb5bb1d7ce97233d4c0028d3054cc065163f3bc058d6159eb00bbc17' ||
        q.y!.toBigInteger()!.toRadixString(16).padLeft(64,'0') != 'c1f5f0bd5c029d246da3435b9e3f1b887307c6d2046725d69eb510424104690f') {
      throw StateError('Firmware public key mismatch');
    }
    final message = Uint8List.fromList([...ascii.encode('LYNRACONTROL|FW|PROFILE|'), ...manifest.sublist(0,106)]);
    final signer = ECDSASigner(SHA256Digest(), HMac(SHA256Digest(),64));
    signer.init(true, PrivateKeyParameter<ECPrivateKey>(keys.privateKey));
    final sig = signer.generateSignature(message) as ECSignature;
    final verifier = ECDSASigner(SHA256Digest());
    verifier.init(false, PublicKeyParameter<ECPublicKey>(keys.publicKey));
    if (!verifier.verifySignature(message,sig)) throw StateError('Signature verification failed');
    void put(int offset, BigInt n) {
      for (var i=31;i>=0;i--) {
        manifest[offset+i] = (n & BigInt.from(255)).toInt();
        n >>= 8;
      }
    }
    put(106,sig.r);
    put(138,sig.s);
    return manifest;
  }
}
