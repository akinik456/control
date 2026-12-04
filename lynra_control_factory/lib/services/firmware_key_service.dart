import 'dart:io';
import 'dart:convert';
import 'dart:math';
import 'dart:typed_data';
import 'package:pointycastle/export.dart';

class FirmwareKeyService {
  static AsymmetricKeyPair<PublicKey, PrivateKey> generateKeyPair() {
    final random = Random.secure();

    final secureRandom = FortunaRandom();

    secureRandom.seed(
      KeyParameter(
        Uint8List.fromList(
          List<int>.generate(32, (_) => random.nextInt(256)),
        ),
      ),
    );

    final generator = ECKeyGenerator();

    generator.init(
      ParametersWithRandom(
        ECKeyGeneratorParameters(
          ECDomainParameters('prime256v1'),
        ),
        secureRandom,
      ),
    );

    return generator.generateKeyPair();
  }
	static const String keyDirectory = r'C:\LynraKeys\Firmware';

static String get privateKeyPath =>
    '$keyDirectory\\private_key.json';

static String get publicKeyPath =>
    '$keyDirectory\\public_key.json';

static bool keysExist() {
  return File(privateKeyPath).existsSync() &&
      File(publicKeyPath).existsSync();
}

static void saveKeyPair(
  ECPrivateKey privateKey,
  ECPublicKey publicKey,
) {
  Directory(keyDirectory).createSync(recursive: true);

  final privateFile = File(privateKeyPath);
  final publicFile = File(publicKeyPath);

  if (privateFile.existsSync() || publicFile.existsSync()) {
    throw StateError('Mevcut anahtarların üzerine yazılamaz.');
  }

  final privateData = {
    'curve': 'prime256v1',
    'd': privateKey.d!.toRadixString(16).padLeft(64, '0'),
  };

  final publicData = {
    'curve': 'prime256v1',
    'x': publicKey.Q!.x!.toBigInteger()!
        .toRadixString(16).padLeft(64, '0'),
    'y': publicKey.Q!.y!.toBigInteger()!
        .toRadixString(16).padLeft(64, '0'),
  };

  privateFile.writeAsStringSync(
    jsonEncode(privateData),
    flush: true,
  );

  publicFile.writeAsStringSync(
    jsonEncode(publicData),
    flush: true,
  );
}

static AsymmetricKeyPair<ECPublicKey, ECPrivateKey>
    loadKeyPair() {
  final privateData = jsonDecode(
    File(privateKeyPath).readAsStringSync(),
  );

  final publicData = jsonDecode(
    File(publicKeyPath).readAsStringSync(),
  );

  final domain = ECDomainParameters('prime256v1');

  final d = BigInt.parse(privateData['d'], radix: 16);
  final x = BigInt.parse(publicData['x'], radix: 16);
  final y = BigInt.parse(publicData['y'], radix: 16);

  if (d <= BigInt.zero || d >= domain.n) {
    throw StateError('Geçersiz private key.');
  }

  final q = domain.G * d;

  if (q == null ||
      q.x!.toBigInteger() != x ||
      q.y!.toBigInteger() != y) {
    throw StateError('Anahtar çifti eşleşmiyor.');
  }

  return AsymmetricKeyPair<ECPublicKey, ECPrivateKey>(
    ECPublicKey(q, domain),
    ECPrivateKey(d, domain),
  );
}
}
