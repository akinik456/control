import 'package:cloud_firestore/cloud_firestore.dart';
import 'package:firebase_auth/firebase_auth.dart';
import 'package:flutter/material.dart';

import '../services/received_program_service.dart';
import 'program_editor_page.dart';

/// Visible only while the currently signed-in account has unread programs.
class ReceivedProgramsButton extends StatelessWidget {
  const ReceivedProgramsButton({super.key, required this.isTurkish});
  final bool isTurkish;

  @override
  Widget build(BuildContext context) {
    return StreamBuilder<User?>(
      stream: FirebaseAuth.instance.authStateChanges(),
      initialData: FirebaseAuth.instance.currentUser,
      builder: (context, snapshot) {
        final uid = snapshot.data?.uid;
        if (uid == null || FirebaseAuth.instance.currentUser?.uid != uid) {
          return const SizedBox.shrink();
        }
        return _ReceivedProgramsForAccount(
          key: ValueKey(uid), uid: uid, isTurkish: isTurkish,
        );
      },
    );
  }
}

class _ReceivedProgramsForAccount extends StatefulWidget {
  const _ReceivedProgramsForAccount({
    super.key, required this.uid, required this.isTurkish,
  });
  final String uid;
  final bool isTurkish;

  @override
  State<_ReceivedProgramsForAccount> createState() => _ReceivedProgramsForAccountState();
}

class _ReceivedProgramsForAccountState extends State<_ReceivedProgramsForAccount> {
  late final _stream = ReceivedProgramService.watch(widget.uid);
  bool _opening = false;

  Future<void> _open() async {
    if (_opening || FirebaseAuth.instance.currentUser?.uid != widget.uid) return;
    setState(() => _opening = true);
    try {
      final selected = await Navigator.of(context).push<ReceivedProgramSelection>(
        MaterialPageRoute<ReceivedProgramSelection>(
          builder: (_) => ReceivedProgramsPage(uid: widget.uid, isTurkish: widget.isTurkish),
        ),
      );
      if (!mounted || selected == null ||
          FirebaseAuth.instance.currentUser?.uid != widget.uid) return;
      await ProgramEditorPage.openReceivedProgram(context, selected.program,
        expectedUid: widget.uid, receivedDocumentId: selected.documentId);
    } finally {
      if (mounted) setState(() => _opening = false);
    }
  }

  @override
  Widget build(BuildContext context) {
    return StreamBuilder<QuerySnapshot<Map<String, dynamic>>>(
      stream: _stream,
      builder: (context, snapshot) {
        if (snapshot.hasError || !snapshot.hasData ||
            FirebaseAuth.instance.currentUser?.uid != widget.uid) {
          return const SizedBox.shrink();
        }
        final count = ReceivedProgramService.unread(snapshot.data!).length;
        if (count == 0) return const SizedBox.shrink();
        return Padding(
          padding: const EdgeInsets.only(top: 12),
          child: FilledButton.tonalIcon(
            onPressed: _opening ? null : _open,
            icon: const Icon(Icons.mark_email_unread_outlined),
            label: Text(widget.isTurkish
              ? 'Gelen Programlar ($count)' : 'Incoming Programs ($count)'),
          ),
        );
      },
    );
  }
}

class ReceivedProgramsPage extends StatefulWidget {
  const ReceivedProgramsPage({super.key, required this.uid, required this.isTurkish});
  final String uid;
  final bool isTurkish;

  @override
  State<ReceivedProgramsPage> createState() => _ReceivedProgramsPageState();
}

class _ReceivedProgramsPageState extends State<ReceivedProgramsPage> {
  late final _stream = ReceivedProgramService.watch(widget.uid);
  String? _loadingId;
  bool get _tr => widget.isTurkish;

  Future<void> _select(String id) async {
    if (_loadingId != null || FirebaseAuth.instance.currentUser?.uid != widget.uid) return;
    setState(() => _loadingId = id);
    try {
      final selected = await ReceivedProgramService.load(widget.uid, id);
      if (!mounted || FirebaseAuth.instance.currentUser?.uid != widget.uid ||
          ModalRoute.of(context)?.isCurrent != true) return;
      Navigator.of(context).pop(selected);
    } catch (_) {
      if (mounted && FirebaseAuth.instance.currentUser?.uid == widget.uid) {
        ScaffoldMessenger.of(context).showSnackBar(SnackBar(
          content: Text(_tr ? 'Program açılamadı. Bağlantıyı kontrol edip tekrar deneyin.'
            : 'Unable to open program. Check the connection and try again.'),
        ));
      }
    } finally {
      if (mounted) setState(() => _loadingId = null);
    }
  }

  String _date(Object? value) {
    if (value is! Timestamp) return _tr ? 'Tarih bilinmiyor' : 'Date unknown';
    final d = value.toDate().toLocal();
    String two(int v) => v.toString().padLeft(2, '0');
    return '${two(d.day)}.${two(d.month)}.${d.year} ${two(d.hour)}:${two(d.minute)}';
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(title: Text(_tr ? 'Gelen Programlar' : 'Incoming Programs')),
      body: StreamBuilder<User?>(
        stream: FirebaseAuth.instance.authStateChanges(),
        initialData: FirebaseAuth.instance.currentUser,
        builder: (context, auth) {
          if (auth.data?.uid != widget.uid || FirebaseAuth.instance.currentUser?.uid != widget.uid) {
            return Center(child: Text(_tr ? 'Oturum değişti.' : 'Account changed.'));
          }
          return StreamBuilder<QuerySnapshot<Map<String, dynamic>>>(
            stream: _stream,
            builder: (context, snapshot) {
              if (snapshot.hasError) {
                return Center(child: Text(_tr ? 'Gelen programlar okunamadı.' : 'Unable to read incoming programs.'));
              }
              if (!snapshot.hasData) return const Center(child: CircularProgressIndicator());
              final docs = ReceivedProgramService.unread(snapshot.data!);
              if (docs.isEmpty) {
                return Center(child: Text(_tr ? 'Yeni program yok.' : 'No new programs.'));
              }
              return ListView.separated(
                padding: const EdgeInsets.all(16),
                itemCount: docs.length,
                separatorBuilder: (_, __) => const SizedBox(height: 8),
                itemBuilder: (context, index) {
                  final doc = docs[index];
                  final data = doc.data();
                  final name = data['name'];
                  return Card(
                    child: ListTile(
                      leading: const Icon(Icons.description_outlined),
                      title: Text(name is String && name.trim().isNotEmpty
                        ? name : (_tr ? 'Adsız Program' : 'Untitled Program')),
                      subtitle: Text('${_tr ? 'Geliş' : 'Received'}: ${_date(data['createdAt'])}'),
                      trailing: _loadingId == doc.id
                        ? const SizedBox(width: 22, height: 22, child: CircularProgressIndicator(strokeWidth: 2))
                        : TextButton(
                            onPressed: _loadingId == null ? () => _select(doc.id) : null,
                            child: Text(_tr ? 'Aç' : 'Open'),
                          ),
                      onTap: _loadingId == null ? () => _select(doc.id) : null,
                    ),
                  );
                },
              );
            },
          );
        },
      ),
    );
  }
}
