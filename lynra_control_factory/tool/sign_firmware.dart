import 'dart:io';
import '../lib/services/firmware_signing_service.dart';

void main(List<String> args) {
  if (args.length != 5) {
    stderr.writeln('Usage: dart run tool/sign_firmware.dart <firmware.bin> <model> <ESP32|ESP32-S3> <hardware> <version>');
    exitCode = 1;
    return;
  }
  try {
    final file = File(args[0]);
    final output = File('${file.path}.manifest');
    if (output.existsSync()) throw StateError('Manifest already exists');
    final image = file.readAsBytesSync();
    final manifest = FirmwareSigningService.sign(image, model: args[1], target: args[2], hardwareVersion: args[3], version: args[4]);
    output.writeAsBytesSync(manifest, flush: true);
    stdout.writeln('FIRMWARE SIGN OK');
    stdout.writeln('SIZE=${image.length}');
    stdout.writeln('MANIFEST=${manifest.length}');
    stdout.writeln('SHA256=${manifest.sublist(73,105).map((b)=>b.toRadixString(16).padLeft(2,"0")).join()}');
    stdout.writeln('OUTPUT=${output.path}');
  } catch (e) {
    stderr.writeln('SIGN FAILED: $e');
    exitCode = 1;
  }
}
