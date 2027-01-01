import 'package:cloud_firestore/cloud_firestore.dart';
import 'package:firebase_auth/firebase_auth.dart';
import '../models/control_program.dart';

class ReceivedProgramSelection {
  const ReceivedProgramSelection(this.documentId, this.program);
  final String documentId;
  final ControlProgram program;
}

/// Incoming programs are already in the owner's normal cloud program library.
/// The opened marker is independent of program contents and updatedAt.
class ReceivedProgramService {
  static const source = 'remoteRead';
  static const openedField = 'receivedOpenedAt';

  static void _checkAccount(String uid) {
    if (FirebaseAuth.instance.currentUser?.uid != uid) {
      throw StateError('Account changed');
    }
  }

  static CollectionReference<Map<String, dynamic>> _programs(String uid) =>
      FirebaseFirestore.instance.collection('users').doc(uid).collection('programs');

  static Stream<QuerySnapshot<Map<String, dynamic>>> watch(String uid) =>
      _programs(uid).where('source', isEqualTo: source).snapshots();

  static bool isUnread(Map<String, dynamic> data) =>
      data['source'] == source && data[openedField] == null;

  static List<QueryDocumentSnapshot<Map<String, dynamic>>> unread(
      QuerySnapshot<Map<String, dynamic>> snapshot) {
    final docs = snapshot.docs.where((doc) => isUnread(doc.data())).toList();
    int created(QueryDocumentSnapshot<Map<String, dynamic>> doc) {
      final date = doc.data()['createdAt'];
      return date is Timestamp ? date.millisecondsSinceEpoch : 0;
    }
    docs.sort((a, b) => created(b).compareTo(created(a)));
    return docs;
  }

  static Future<ReceivedProgramSelection> load(String uid, String id) async {
    _checkAccount(uid);
    final snapshot = await _programs(uid).doc(id)
        .get(const GetOptions(source: Source.server));
    _checkAccount(uid);
    final data = snapshot.data();
    if (data == null || data['source'] != source || data['program'] is! Map) {
      throw StateError('Received program not found');
    }
    final raw = Map<String, dynamic>.from(data['program'] as Map);
    if (raw['formatVersion'] != 2 && raw['formatVersion'] != 3 && raw['formatVersion'] != 4) throw const FormatException('Invalid program format');
    final program = ControlProgram.fromJson(raw);
    if (program.controlBlocks.isEmpty) throw const FormatException('Empty program');
    return ReceivedProgramSelection(id, program);
  }

  static Future<void> markOpened(String uid, String id) async {
    _checkAccount(uid);
    final ref = _programs(uid).doc(id);
    // No offline queued write, no upsert, no modification to program contents.
    await FirebaseFirestore.instance.runTransaction<void>((transaction) async {
      _checkAccount(uid);
      final snapshot = await transaction.get(ref);
      _checkAccount(uid);
      final data = snapshot.data();
      if (data != null && isUnread(data)) {
        transaction.update(ref, {openedField: FieldValue.serverTimestamp()});
      }
    });
  }
}
