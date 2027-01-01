import 'dart:async';
import 'dart:convert';

import 'package:firebase_auth/firebase_auth.dart';
import 'package:http/http.dart' as http;

import '../models/control_block.dart';
import '../models/control_program.dart';
import '../models/signal_ref.dart';
import 'lynra_native_engine.dart';

class AiProgramQuota {
  final int limit;
  final int remaining;
  final DateTime resetAt;

  const AiProgramQuota({
    required this.limit,
    required this.remaining,
    required this.resetAt,
  });

  static AiProgramQuota? fromJson(Object? value) {
    if (value is! Map ||
        value['limit'] is! int ||
        value['remaining'] is! int ||
        value['resetAt'] is! int) return null;
    final limit = value['limit'] as int;
    final remaining = value['remaining'] as int;
    if (limit <= 0 || remaining < 0 || remaining > limit) return null;
    try {
      return AiProgramQuota(
        limit: limit,
        remaining: remaining,
        resetAt: DateTime.fromMillisecondsSinceEpoch(
            value['resetAt'] as int, isUtc: true).toLocal(),
      );
    } catch (_) {
      return null;
    }
  }
}

class AiConversationMessage {
  final String role;
  final String content;
  const AiConversationMessage(this.role, this.content);

  Map<String, String> toJson() => {'role': role, 'content': content};
}

enum AiProgramStatus { program, clarify, unsupported }

class AiProgramResult {
  final AiProgramStatus status;
  final String message;
  final ControlProgram? program;
  final AiProgramQuota? quota;
  final Map<String, dynamic>? draftContext;
  final int repairAttempts;
  final List<String> repairDiagnostics;

  const AiProgramResult({
    required this.status,
    required this.message,
    required this.program,
    required this.quota,
    this.draftContext,
    this.repairAttempts = 0,
    this.repairDiagnostics = const [],
  });
}

class AiProgramException implements Exception {
  final String message;
  final AiProgramQuota? quota;

  const AiProgramException(this.message, {this.quota});

  @override
  String toString() => message;
}

/// The client sends only natural-language text and its Firebase ID token.
/// OpenAI credentials, model selection, quotas and compiler remain server-side.
class AiProgramService {
  static final _endpoint = Uri.parse(
      'https://europe-west1-lynracontrol.cloudfunctions.net/generateAiProgram');

  static String _errorMessage(int status, Object? code) {
    switch (code) {
      case 'AUTH':
        return 'Oturum geçersiz. Hesabından çıkıp tekrar giriş yap.';
      case 'ACCOUNT':
      case 'DEVICE_ACCOUNT':
        return 'Bu işlem için normal LynraControl kullanıcı hesabı gerekli.';
      case 'DAILY_LIMIT':
        return 'Günlük yapay zekâ kullanım limitin doldu.';
      case 'GLOBAL_LIMIT':
        return 'Bugünkü genel yapay zekâ kullanım limiti doldu.';
      case 'PROMPT':
        return 'Program açıklaması boş veya çok uzun.';
      case 'SESSION_TOO_LONG':
        return 'Oturum çok uzadı. Yeni oturum açıp devam et.';
      case 'SESSION_INVALID':
        return 'Oturum geçmişi geçersiz. Yeni oturum aç.';
      case 'INVALID_DRAFT':
        return 'Üretilen program doğrulanamadı. Geçersiz taslak açılmadı.';
      case 'AI_CONFIG':
      case 'AI_UNAVAILABLE':
      case 'AI_INVALID':
        return 'Yapay zekâ hizmeti şu anda kullanılamıyor. Daha sonra tekrar dene.';
      default:
        return status == 401
            ? 'Oturum doğrulanamadı. Tekrar giriş yap.'
            : status == 429
                ? 'Kullanım limitine ulaşıldı. Daha sonra tekrar dene.'
                : 'Program oluşturulamadı (HTTP $status).';
    }
  }

  static bool _sameAccount(String uid) =>
      FirebaseAuth.instance.currentUser?.uid == uid;

  /// Uses the existing native engine only to validate/load an isolated
  /// program. No scan, BLE, Wi-Fi, device command, or automatic save.
  static ControlProgram _decodeProgram(Map raw) {
    final json = Map<String, dynamic>.from(raw);
    final version = json['formatVersion'];
    if (version != 2 && version != 3 && version != 4) {
      throw const FormatException('Program version');
    }
    final program = ControlProgram.fromJson(json);
    if (program.name.trim().isEmpty ||
        program.name.length > 80 ||
        program.steps.isNotEmpty ||
        program.controlBlocks.length != 1 ||
        (version != 4 && program.hasRtc != (version == 3)) ||
        program.hasIqM != (version == 4)) {
      throw const FormatException('Program format');
    }
    final rules = program.controlBlocks.single.groups;
    if (rules.isEmpty || rules.length > ControlProgramLimits.maxRules ||
        rules.map((r) => r.id).toSet().length != rules.length) {
      throw const FormatException('Rule count/id');
    }
    for (final rule in rules) {
      if (rule.effectiveConditionCount < 1 ||
          rule.effectiveConditionCount > ControlProgramLimits.maxConditions ||
          rule.actions.isEmpty ||
          rule.actions.length > ControlProgramLimits.maxActions ||
          rule.effectiveConditions.any((c) =>
              !c.isRtc && !c.isStartup &&
              !SignalRef.isSource(c.inputIndex, physical: 4)) ||
          rule.actions.any((a) => a.type != ControlActionType.delay &&
              !SignalRef.isTarget(a.outputIndex, physical: 4))) {
        throw const FormatException('Rule bounds');
      }
    }
    program.validateSignals(version: version as int);
    final engine = LynraNativeEngine(program);
    engine.dispose();
    return program;
  }

  static Future<AiProgramResult> generate({
    required String prompt,
    required String expectedUid,
    List<AiConversationMessage> history = const [],
    Map<String, dynamic>? previousDraft,
  }) async {
    final text = prompt.trim();
    if (text.isEmpty || utf8.encode(text).length > 6000) {
      throw const AiProgramException('Program açıklaması boş veya çok uzun.');
    }
    final transcript = history.map((m) => m.toJson()).toList();
    if (transcript.length > 40 ||
        utf8.encode(jsonEncode(transcript)).length > 18000) {
      throw const AiProgramException('Oturum çok uzadı. Yeni oturum açıp devam et.');
    }
    final body = <String, dynamic>{'prompt': text};
    if (transcript.isNotEmpty) {
      body['history'] = transcript;
      if (previousDraft != null &&
          utf8.encode(jsonEncode(previousDraft)).length <= 32768) {
        body['previousDraft'] = previousDraft;
      }
    }
    final user = FirebaseAuth.instance.currentUser;
    if (user == null || user.uid != expectedUid) {
      throw const AiProgramException('Oturum değişti. Tekrar giriş yap.');
    }

    http.Response response;
    try {
      final token = await user.getIdToken().timeout(const Duration(seconds: 20));
      if (token == null || token.isEmpty || !_sameAccount(expectedUid)) {
        throw const AiProgramException('Oturum değişti. Tekrar giriş yap.');
      }
      response = await http.post(
        _endpoint,
        headers: {
          'Authorization': 'Bearer $token',
          'Content-Type': 'application/json',
        },
        body: jsonEncode(body),
      ).timeout(const Duration(seconds: 250));
    } on AiProgramException {
      rethrow;
    } on TimeoutException {
      throw const AiProgramException(
          'Yanıt zamanında alınamadı. Bir veya daha fazla istek hakkı kullanılmış olabilir.');
    } on FirebaseAuthException {
      throw const AiProgramException('Oturum doğrulanamadı. Tekrar giriş yap.');
    } catch (_) {
      throw const AiProgramException('İnternet bağlantısı veya sunucu erişimi başarısız.');
    }
    if (!_sameAccount(expectedUid)) {
      throw const AiProgramException('Oturum değişti. Tekrar giriş yap.');
    }

    Map<String, dynamic>? data;
    try {
      if (response.bodyBytes.length <= 131072) {
        final decoded = jsonDecode(utf8.decode(response.bodyBytes));
        if (decoded is Map) data = Map<String, dynamic>.from(decoded);
      }
    } catch (_) {
      // The HTTP status below still provides a safe error message.
    }
    final quota = AiProgramQuota.fromJson(data?['quota']);
    final rawRepairs = data?['repairAttempts'];
    final repairAttempts = rawRepairs is int && rawRepairs >= 0 && rawRepairs <= 2
        ? rawRepairs : 0;
    if (response.statusCode != 200) {
      var message = _errorMessage(response.statusCode, data?['code']);
      if (data?['code'] == 'INVALID_DRAFT') {
        final diagnostic = data?['diagnostic'];
        if (diagnostic is Map) {
          final location = diagnostic['location'];
          final detail = diagnostic['message'];
          if (location is String && location.length <= 180 &&
              detail is String && detail.length <= 500) {
            message += '\n$location: $detail';
          }
        }
        if (repairAttempts > 0) {
          message += '\n$repairAttempts otomatik düzeltme denendi.';
        }
      }
      throw AiProgramException(message, quota: quota);
    }
    if (data == null || data['message'] is! String ||
        (data['message'] as String).trim().isEmpty || quota == null) {
      throw AiProgramException('Sunucudan geçersiz yanıt geldi.', quota: quota);
    }
    final status = switch (data['status']) {
      'program' => AiProgramStatus.program,
      'clarify' => AiProgramStatus.clarify,
      'unsupported' => AiProgramStatus.unsupported,
      _ => null,
    };
    if (status == null) {
      throw AiProgramException('Sunucudan geçersiz yanıt geldi.', quota: quota);
    }

    ControlProgram? program;
    if (status == AiProgramStatus.program) {
      try {
        final raw = data['program'];
        if (raw is! Map) throw const FormatException('Missing program');
        program = _decodeProgram(raw);
      } catch (_) {
        throw AiProgramException(
          'Program uygulamanın mevcut C motoruyla doğrulanamadı. '
          'Program açılmadı.', quota: quota);
      }
    } else if (data['program'] != null) {
      throw AiProgramException('Sunucudan geçersiz yanıt geldi.', quota: quota);
    }

    final rawContext = data['draftContext'];
    final draftContext = program != null && rawContext is Map &&
        utf8.encode(jsonEncode(rawContext)).length <= 32768
        ? Map<String, dynamic>.from(rawContext)
        : null;

    final repairDiagnostics = <String>[];
    final rawDiagnostics = data['repairDiagnostics'];
    if (rawDiagnostics is List && rawDiagnostics.length <= 2) {
      for (final entry in rawDiagnostics) {
        if (entry is! Map) continue;
        final location = entry['location'];
        final detail = entry['message'];
        if (location is String && location.length <= 180 &&
            detail is String && detail.length <= 500) {
          repairDiagnostics.add('$location: $detail');
        }
      }
    }

    return AiProgramResult(
      status: status,
      message: (data['message'] as String).trim(),
      program: program,
      quota: quota,
      draftContext: draftContext,
      repairAttempts: repairAttempts,
      repairDiagnostics: repairDiagnostics,
    );
  }
}
