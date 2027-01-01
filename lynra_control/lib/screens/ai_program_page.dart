import 'package:firebase_auth/firebase_auth.dart';
import 'package:flutter/material.dart';

import '../models/control_block.dart';
import '../models/control_program.dart';
import '../services/ai_program_service.dart';
import '../services/program_description_service.dart';

class AiProgramPage extends StatefulWidget {
  final String expectedUid;
  final Future<bool> Function() confirmReplace;

  const AiProgramPage({
    super.key,
    required this.expectedUid,
    required this.confirmReplace,
  });

  @override
  State<AiProgramPage> createState() => _AiProgramPageState();
}

class _AiProgramPageState extends State<AiProgramPage> {
  final _prompt = TextEditingController();
  final _scroll = ScrollController();
  // This is page-lifetime memory only. Never saved in preferences/Firestore.
  final List<AiConversationMessage> _history = [];
  Map<String, dynamic>? _lastDraftContext;
  AiProgramResult? _result;
  AiProgramQuota? _quota;
  String? _error;
  bool _busy = false;
  bool _opening = false;

  bool get _sameAccount =>
      FirebaseAuth.instance.currentUser?.uid == widget.expectedUid;
  bool get _promptChanged => _prompt.text.trim().isNotEmpty;
  bool get _quotaExhausted => _quota != null &&
      _quota!.remaining == 0 &&
      DateTime.now().isBefore(_quota!.resetAt);

  @override
  void dispose() {
    _scroll.dispose();
    _prompt.dispose();
    super.dispose();
  }

  Future<void> _generate() async {
    if (_busy || _opening || _prompt.text.trim().isEmpty) return;
    if (!_sameAccount) {
      setState(() => _error = 'Oturum değişti. Tekrar giriş yap.');
      return;
    }
    final text = _prompt.text.trim();
    FocusScope.of(context).unfocus();
    setState(() {
      _busy = true;
      _error = null;
    });
    try {
      final result = await AiProgramService.generate(
        prompt: text,
        expectedUid: widget.expectedUid,
        history: List.of(_history),
        previousDraft: _lastDraftContext,
      );
      if (!mounted) return;
      setState(() {
        _history.add(AiConversationMessage('user', text));
        _history.add(AiConversationMessage('assistant', result.message));
        _prompt.clear();
        _result = result;
        if (result.program != null) {
          _lastDraftContext = result.draftContext;
        }
        _quota = result.quota ?? _quota;
      });
    } on AiProgramException catch (e) {
      if (!mounted) return;
      setState(() {
        _error = e.message;
        _quota = e.quota ?? _quota;
      });
    } catch (_) {
      if (mounted) {
        setState(() => _error = 'Program oluşturulamadı.');
      }
    } finally {
      if (mounted) {
        setState(() => _busy = false);
        _scrollToBottom();
      }
    }
  }

  void _scrollToBottom() {
    WidgetsBinding.instance.addPostFrameCallback((_) {
      if (mounted && _scroll.hasClients) {
        _scroll.animateTo(_scroll.position.maxScrollExtent,
          duration: const Duration(milliseconds: 220), curve: Curves.easeOut);
      }
    });
  }

  Future<void> _newSession() async {
    if (_busy || _opening) return;
    if (_history.isNotEmpty || _prompt.text.trim().isNotEmpty) {
      final clear = await showDialog<bool>(
        context: context,
        builder: (ctx) => AlertDialog(
          title: const Text('Yeni Oturum'),
          content: const Text('Bu sohbetin geçmişi ve hazırlanan YZ taslağı silinecek. '
              'Editöründeki program ve günlük limitin değişmeyecek.'),
          actions: [
            TextButton(onPressed: () => Navigator.pop(ctx, false),
              child: const Text('Vazgeç')),
            FilledButton(onPressed: () => Navigator.pop(ctx, true),
              child: const Text('Yeni Başla')),
          ],
        ),
      );
      if (!mounted || clear != true) return;
    }
    setState(() {
      _history.clear();
      _lastDraftContext = null;
      _prompt.clear();
      _result = null;
      _error = null;
      // Quota deliberately stays unchanged.
    });
    if (_scroll.hasClients) _scroll.jumpTo(0);
  }

  Widget _messageBubble(AiConversationMessage message) {
    final scheme = Theme.of(context).colorScheme;
    final isUser = message.role == 'user';
    return Align(
      alignment: isUser ? Alignment.centerRight : Alignment.centerLeft,
      child: ConstrainedBox(
        constraints: const BoxConstraints(maxWidth: 560),
        child: Container(
          margin: EdgeInsets.only(top: 5, bottom: 5,
            left: isUser ? 24 : 0, right: isUser ? 0 : 24),
          padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 10),
          decoration: BoxDecoration(
            color: isUser ? scheme.primary.withValues(alpha: 0.12)
                : scheme.surfaceContainerHighest,
            borderRadius: BorderRadius.circular(12),
          ),
          child: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Text(isUser ? 'Sen' : 'YZ',
                style: TextStyle(fontSize: 11, fontWeight: FontWeight.w600,
                  color: scheme.primary)),
              const SizedBox(height: 4),
              SelectableText(message.content),
            ],
          ),
        ),
      ),
    );
  }

  Future<void> _openProgram() async {
    final program = _result?.program;
    if (program == null || _promptChanged || _busy || _opening) return;
    if (!_sameAccount) {
      setState(() => _error = 'Oturum değişti. Tekrar giriş yap.');
      return;
    }
    setState(() => _opening = true);
    try {
      // Ask only now. Cancel leaves the generated draft visible and leaves
      // the old editor program, saved IDs and fingerprints untouched.
      final confirmed = await widget.confirmReplace();
      if (!mounted || !confirmed || !_sameAccount) return;
      Navigator.of(context).pop(program);
    } finally {
      if (mounted) setState(() => _opening = false);
    }
  }

  Widget _rulePreview(ControlConditionGroup rule, int number) {
    final theme = Theme.of(context);
    return Container(
      margin: const EdgeInsets.only(top: 8),
      padding: const EdgeInsets.all(12),
      decoration: BoxDecoration(
        borderRadius: BorderRadius.circular(10),
        border: Border.all(color: theme.colorScheme.outline),
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Text('KURAL $number', style: TextStyle(
            fontWeight: FontWeight.w700,
            color: theme.colorScheme.primary,
          )),
          const SizedBox(height: 8),
          Text('EĞER  ${ProgramDescriptionService.conditions(rule)}'),
          const SizedBox(height: 6),
          for (final action in rule.actions)
            Padding(
              padding: const EdgeInsets.only(bottom: 6),
              child: Text(action.type == ControlActionType.delay
                  ? 'İSE  ${ProgramDescriptionService.seconds(action.durationMs)} bekle.'
                  : 'İSE  ${ProgramDescriptionService.describe(rule, action).text}'),
            ),
        ],
      ),
    );
  }

  Widget _resultCard(AiProgramResult result) {
    final scheme = Theme.of(context).colorScheme;
    final program = result.program;
    final title = switch (result.status) {
      AiProgramStatus.program => 'Program hazır',
      AiProgramStatus.clarify => 'Biraz daha bilgi gerekli',
      AiProgramStatus.unsupported => 'Desteklenmeyen istek',
    };
    final icon = switch (result.status) {
      AiProgramStatus.program => Icons.check_circle_outline,
      AiProgramStatus.clarify => Icons.help_outline,
      AiProgramStatus.unsupported => Icons.info_outline,
    };
    final rules = program?.controlBlocks.expand((b) => b.groups).toList();
    return Card(
      child: Padding(
        padding: const EdgeInsets.all(14),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            Row(children: [
              Icon(icon, color: scheme.primary),
              const SizedBox(width: 8),
              Expanded(child: Text(title,
                style: Theme.of(context).textTheme.titleMedium)),
            ]),
            const SizedBox(height: 8),
            Text(result.message),
            if (result.repairAttempts > 0)
              ExpansionTile(
                tilePadding: EdgeInsets.zero,
                title: Text('${result.repairAttempts} otomatik düzeltme denendi.',
                  style: TextStyle(color: scheme.onSurfaceVariant)),
                children: [
                  for (final detail in result.repairDiagnostics)
                    Padding(
                      padding: const EdgeInsets.only(bottom: 6),
                      child: Text(detail),
                    ),
                ],
              ),
            if (program != null && rules != null) ...[
              const Divider(height: 24),
              Text(program.name, style: Theme.of(context).textTheme.titleMedium),
              const SizedBox(height: 4),
              Text('${rules.length} kural · C motoru doğrulaması başarılı'),
              for (var i = 0; i < rules.length; i++)
                _rulePreview(rules[i], i + 1),
              const SizedBox(height: 12),
              const Text('Cihaza göndermeden önce programı incele ve simülasyonda dene.'),
              const SizedBox(height: 12),
              FilledButton.icon(
                onPressed: _promptChanged || _busy || _opening ? null : _openProgram,
                icon: const Icon(Icons.edit_note),
                label: const Text('Editörde Aç'),
              ),
              if (_promptChanged)
                const Text('Yeni mesajın var. Gönder veya metni temizle.'),
            ] else if (result.status == AiProgramStatus.clarify) ...[
              const SizedBox(height: 8),
              Text('Sadece eksik bilgileri aşağıya cevap olarak yaz.',
                style: TextStyle(color: scheme.onSurfaceVariant)),
            ],
          ],
        ),
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
    final scheme = Theme.of(context).colorScheme;
    return Scaffold(
      appBar: AppBar(
        title: const Text('YZ ile Program'),
        actions: [
          TextButton.icon(
            onPressed: _busy || _opening ? null : _newSession,
            icon: const Icon(Icons.refresh),
            label: const Text('Yeni Oturum'),
          ),
        ],
      ),
      body: SafeArea(
        child: Center(
          child: ConstrainedBox(
            constraints: const BoxConstraints(maxWidth: 760),
            child: ListView(
              controller: _scroll,
              padding: const EdgeInsets.all(16),
              children: [
                if (_history.isEmpty) ...[
                  Text('Ne yapmak istiyorsun?',
                      style: Theme.of(context).textTheme.titleLarge),
                  const SizedBox(height: 8),
                ],
                for (var i = 0; i < _history.length; i++)
                  // The most recent assistant message is in the result card.
                  if (_result == null || i != _history.length - 1)
                    _messageBubble(_history[i]),
                if (_result != null) ...[
                  const SizedBox(height: 8),
                  _resultCard(_result!),
                ],
                const SizedBox(height: 12),
                TextField(
                  controller: _prompt,
                  enabled: !_busy && !_opening,
                  minLines: 4,
                  maxLines: 8,
                  maxLength: 1500,
                  keyboardType: TextInputType.multiline,
                  decoration: InputDecoration(
                    border: const OutlineInputBorder(),
                    hintText: _history.isEmpty
                        ? 'Ne yapmak istediğini anlat…'
                        : 'Cevabını veya istediğin değişikliği yaz…',
                    alignLabelWithHint: true,
                  ),
                  onChanged: (_) => setState(() => _error = null),
                ),
                FilledButton.icon(
                  onPressed: _busy || _opening || _quotaExhausted ||
                      _prompt.text.trim().isEmpty ? null : _generate,
                  icon: _busy
                      ? const SizedBox(width: 18, height: 18,
                          child: CircularProgressIndicator(strokeWidth: 2))
                      : const Icon(Icons.auto_awesome),
                  label: Text(_busy ? 'YZ oluşturuyor ve doğruluyor…'
                      : _history.isEmpty ? 'Program Oluştur' : 'Gönder'),
                ),
                if (_quota != null)
                  Padding(
                    padding: const EdgeInsets.only(top: 8),
                    child: Text('Bugün kalan istek: ${_quota!.remaining}/${_quota!.limit}',
                        textAlign: TextAlign.end,
                        style: TextStyle(color: scheme.onSurfaceVariant)),
                  ),
                if (_busy)
                  const Padding(
                    padding: EdgeInsets.only(top: 12),
                    child: LinearProgressIndicator(),
                  ),
                if (_error != null) ...[
                  const SizedBox(height: 12),
                  Text(_error!, style: TextStyle(color: scheme.error)),
                ],
              ],
            ),
          ),
        ),
      ),
    );
  }
}
