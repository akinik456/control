import 'package:pointycastle/export.dart';
import '../lib/services/firmware_key_service.dart';

void main() {
  if (!FirmwareKeyService.keysExist()) {
    final pair = FirmwareKeyService.generateKeyPair();
    FirmwareKeyService.saveKeyPair(
      pair.privateKey as ECPrivateKey,
      pair.publicKey as ECPublicKey,
    );
  }
  final pair = FirmwareKeyService.loadKeyPair();
  print('FIRMWARE KEYS OK');
  print('X=${pair.publicKey.Q!.x!.toBigInteger()!.toRadixString(16).padLeft(64, '0')}');
  print('Y=${pair.publicKey.Q!.y!.toBigInteger()!.toRadixString(16).padLeft(64, '0')}');
}
