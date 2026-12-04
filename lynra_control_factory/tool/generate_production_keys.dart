import 'dart:convert';
import 'dart:io';
import 'package:pointycastle/export.dart';
import '../lib/services/license_service.dart';

void main() {
  final directory = Directory(r'C:\LynraKeys\Production');
  final privateFile = File('${directory.path}\\private_key.json');
  final publicFile = File('${directory.path}\\public_key.json');
  try {
    if (privateFile.existsSync() || publicFile.existsSync()) {
      throw StateError('Production key files already exist; refusing overwrite.');
    }
    directory.createSync(recursive: true);
    final pair = LicenseService.generateKeyPair();
    final privateKey = pair.privateKey as ECPrivateKey;
    final publicKey = pair.publicKey as ECPublicKey;
    final d = privateKey.d!.toRadixString(16).padLeft(64, '0');
    final x = publicKey.Q!.x!.toBigInteger()!.toRadixString(16).padLeft(64, '0');
    final y = publicKey.Q!.y!.toBigInteger()!.toRadixString(16).padLeft(64, '0');
    privateFile.createSync(exclusive: true);
    privateFile.writeAsStringSync(jsonEncode({'curve': 'prime256v1', 'd': d}), flush: true);
    publicFile.createSync(exclusive: true);
    publicFile.writeAsStringSync(jsonEncode({'curve': 'prime256v1', 'x': x, 'y': y}), flush: true);
    stdout.writeln('PRODUCTION KEYS OK');
    stdout.writeln('PUBLIC X=$x');
    stdout.writeln('PUBLIC Y=$y');
  } catch (e) {
    stderr.writeln('PRODUCTION KEY ERROR: $e');
    exitCode = 1;
  }
}
