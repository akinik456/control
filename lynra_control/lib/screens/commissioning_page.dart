import 'dart:async';
import 'package:flutter/material.dart';
import '../core/theme/app_preferences.dart';
import '../models/commissioning_snapshot.dart';
import '../models/analog_device_snapshot.dart';
import '../services/lynra_ble_service.dart';

class CommissioningPage extends StatefulWidget {
  const CommissioningPage({super.key});

  @override
  State<CommissioningPage> createState() => _CommissioningPageState();
}

class _CommissioningPageState extends State<CommissioningPage>
    with WidgetsBindingObserver {
  final _ble = LynraBleService.instance;
  late final Object? _connection;
  CommissioningSnapshot? _snapshot;
  AnalogDeviceSnapshot? _analog;
  bool? _analogSupported;

  Future<void> _readAnalog() async {
    if (_analogSupported == false) return;
    try {
      final a = await _ble.readAnalogSnapshot();
      if (!mounted || !_sameLink) return;
      _analogSupported = true;
      final old = _analog;
      if (old != null && old.flags == a.flags && old.raw == a.raw && old.scaled == a.scaled &&
          old.settings?.summary == a.settings?.summary && old.settings?.decimals == a.settings?.decimals) return;
      setState(() { _analog = a; });
    } catch (_) {
      if (!mounted) return;
      if (_analogSupported == null) _analogSupported = false;
      if (_analog != null) setState(() { _analog = null; });
    }
  }
  CommissioningMode _mode = CommissioningMode.idle;
  Timer? _timer;
  Future<void>? _operation;
  Future<void>? _polling;
  Future<bool>? _ending;
  bool _suspended = false, _leaving = false, _uncertain = false;
  String? _message;
  String tr(String a, String b) => AppPreferences.instance.isTurkish ? a : b;

  bool get _sameLink => _ble.isConnected && _connection != null &&
      identical(_connection, _ble.connectedRx);
  bool get _active => _mode != CommissioningMode.idle;
  bool get _busy => _operation != null || _ending != null ||
      (_ble.commandBusy && _polling == null);
  bool get _canAct => _sameLink && !_busy && !_leaving && !_suspended && !_uncertain;

  @override
  void initState() {
    super.initState();
    // Capture this physical BLE connection, never adopt a replacement.
    _connection = _ble.connectedRx;
    WidgetsBinding.instance.addObserver(this);
    _ble.addListener(_onBle);
    WidgetsBinding.instance.addPostFrameCallback((_) {
      if (mounted && _sameLink) unawaited(_refreshInitial());
    });
  }

  void _onBle() {
    if (!mounted) return;
    if (!_sameLink) {
      _timer?.cancel();
      _snapshot = null;
      _analog = null;
      _uncertain = true;
      _message = tr('Bağlantı kesildi. Cihaz test oturumunu sonlandırır.',
          'Connection lost. The device ends the test session.');
    } else if (_polling != null) {
      // Ignore busy notifications from background reads.
      return;
    }
    setState(() {});
  }

  Future<void> _execute(Future<void> Function() fn) async {
    if (!_canAct) return;
    final done = Completer<void>();
    setState(() { _operation = done.future; });
    try {
      // Wait for the current read before sending a foreground command.
      await _polling;
      if (!mounted || !_sameLink || _uncertain || _ending != null ||
          _leaving || _suspended) return;
      await fn();
    } catch (e) {
      if (!mounted) return;
      setState(() {
        _message = tr('İşlem doğrulanamadı: ', 'Could not confirm: ') + e.toString();
        _snapshot = null;
        _uncertain = _active;
      });
    } finally {
      done.complete();
      if (mounted) setState(() { _operation = null; });
      else _operation = null;
    }
    if (_uncertain && _sameLink && mounted) {
      await _finish();
    }
  }

  Future<void> _refreshInitial() async {
    await _execute(() async {
      final s = await _ble.readCommissioning(status: true);
      if (!mounted || !_sameLink) return;
      if (s.mode != CommissioningMode.idle) {
        // Never inherit an earlier page's active session.
        _mode = s.mode;
        _uncertain = true;
        return;
      }
      setState(() { _snapshot = s; _message = null; });
      await _ble.requestIo();
      await _readAnalog();
    });
  }

  Future<void> _stopPlc() async {
    if (!_canAct) return;
    final yes = await _confirm(tr('Program durdurulsun mu?', 'Stop the program?'),
      tr('Cihazın normal çalışması durdurulacak.', 'Normal device operation will stop.'));
    if (!yes || !mounted || !_canAct) return;
    await _execute(() async {
      await _ble.stopForCommissioning();
      final s = await _ble.readCommissioning(status: true);
      await _ble.requestIo();
      if (mounted && _sameLink) setState(() { _snapshot = s; _message = null; });
    });
  }

  Future<bool> _confirm(String title, String content) async =>
      await showDialog<bool>(context: context, builder: (ctx) => AlertDialog(
        title: Text(title), content: Text(content),
        actions: [
          TextButton(onPressed: () => Navigator.pop(ctx, false),
              child: Text(tr('Vazgeç', 'Cancel'))),
          FilledButton(onPressed: () => Navigator.pop(ctx, true),
              child: Text(tr('Onayla', 'Confirm'))),
        ],
      )) ?? false;

  Future<void> _start(CommissioningMode mode) async {
    if (!_canAct || _ble.plcStatus != 'STOP' || _snapshot == null ||
        _ble.manualMode != false) return;
    if (mode == CommissioningMode.outputs) {
      final yes = await _confirm(tr('Fiziksel çıkış testi', 'Physical output test'),
        tr('Bu test gerçek röleleri çalıştırır. Bağlı makine ve yükleri güvenli şekilde ayırdığınızdan emin olun.',
          'This test operates real relays. Ensure machinery and loads are safely disconnected.'));
      if (!yes || !mounted || !_canAct) return;
    }
    await _execute(() async {
      // Mark as potentially active before transmission (lost reply is ambiguous).
      _mode = mode;
      final s = await _ble.beginCommissioning(mode);
      if (!mounted || !_sameLink) return;
      setState(() { _snapshot = s; _message = null; });
      if (mode == CommissioningMode.program) await _readAnalog();
      if (!_suspended && !_leaving) {
        _timer?.cancel();
        _timer = Timer.periodic(const Duration(milliseconds: 700), (_) {
          if (_canAct && _active && _polling == null) unawaited(_poll());
        });
      }
    });
  }

  Future<void> _poll() async {
    if (!_canAct || !_active || _polling != null) return;
    final done = Completer<void>();
    // Silent background read: no spinner or disabled controls.
    _polling = done.future;
    try {
      final s = await _ble.readCommissioning();
      if (!mounted || !_sameLink || _ending != null ||
          _leaving || _suspended) return;
      _accept(s);
      if (_mode == CommissioningMode.program) await _readAnalog();
    } catch (e) {
      if (mounted) {
        _timer?.cancel();
        setState(() {
          _snapshot = null;
          _uncertain = true;
          _message = tr('İşlem doğrulanamadı: ', 'Could not confirm: ') +
              e.toString();
        });
      }
    } finally {
      _polling = null;
      done.complete();
      if (_uncertain && _sameLink && mounted) {
        unawaited(_finish());
      }
    }
  }

  void _accept(CommissioningSnapshot s) {
    if (s.mode != _mode) {
      _timer?.cancel();
      _uncertain = true;
      throw StateError(tr('Test oturumu sona erdi.', 'Test session ended.'));
    }
    final old = _snapshot;
    if (old != null && _message == null &&
        old.mode == s.mode && old.hold == s.hold &&
        old.physicalInputs == s.physicalInputs &&
        old.effectiveInputs == s.effectiveInputs &&
        old.logicalOutputs == s.logicalOutputs &&
        old.physicalOutputs == s.physicalOutputs &&
        old.markers == s.markers && old.forceMask == s.forceMask &&
        old.forceValues == s.forceValues) return;
    setState(() { _snapshot = s; _message = null; });
  }

  Future<void> _editAnalog(AnalogDeviceSnapshot a) async {
    final settings = a.settings;
    if (!_canAct || settings == null || !a.used || !a.test || !a.benchEnabled) return;
    var value = a.present ? settings.rawText(a.raw) : settings.rawText(settings.rawMin);
    String? error;
    final result = await showDialog<(bool, int)>(context: context, builder: (ctx) =>
      StatefulBuilder(builder: (ctx, update) => AlertDialog(
        title: Text('A1 · ${settings.inputLabel}'),
        content: TextFormField(initialValue: value,
          keyboardType: const TextInputType.numberWithOptions(decimal: true, signed: true),
          decoration: InputDecoration(labelText: tr('Test sinyali', 'Test signal'),
            suffixText: settings.rawUnit, errorText: error),
          onChanged: (v) { value = v; }),
        actions: [
          TextButton(onPressed: () => Navigator.pop(ctx), child: Text(tr('Vazgeç', 'Cancel'))),
          TextButton(onPressed: () => Navigator.pop(ctx, (false, 0)),
            child: Text(tr('Sinyali kes', 'Remove signal'))),
          FilledButton(onPressed: () {
            try {
              final raw = settings.parseRaw(value);
              if (raw < -2147483648 || raw > 2147483647) throw const FormatException('Aralık dışında');
              Navigator.pop(ctx, (true, raw));
            } catch (_) { update(() { error = tr('Geçersiz sayı', 'Invalid number'); }); }
          }, child: Text(tr('Uygula', 'Apply'))),
        ],
      )));
    if (result == null || !mounted || !_canAct) return;
    await _execute(() async {
      if (_mode != CommissioningMode.program) return;
      final s = await _ble.setCommissioningAnalogRaw(result.$1, result.$2);
      if (!mounted || !_sameLink) return;
      _accept(s);
      await _readAnalog();
    });
  }

  Widget _analogCard() {
    final a = _analog;
    return _section(tr('Analog giriş A1', 'Analog input A1'), [
      if (a == null) Text(tr('Ölçüm okunamadı.', 'Measurement unavailable.'))
      else ...[
        Text(a.settings?.summary ?? ''),
        Text('${tr("Test sinyali", "Test signal")}: ${a.test ? a.rawText : "—"}'),
        Text(a.test && a.valid ? a.valueText : tr('Sinyal geçersiz', 'Invalid signal'),
          style: TextStyle(color: a.test && a.valid ? Colors.green : Theme.of(context).colorScheme.error)),
        if (a.test && a.used && a.benchEnabled)
          OutlinedButton(onPressed: _canAct ? () => _editAnalog(a) : null,
            child: Text(tr('Test sinyalini değiştir', 'Change test signal'))),
      ],
    ]);
  }

  Future<void> _setInput(int index, int source) => _execute(() async {
    if (_mode != CommissioningMode.program) return;
    final s = await _ble.setCommissioningInput(index, source);
    if (mounted && _sameLink) _accept(s);
  });

  Future<void> _setOutput(int index, bool on) => _execute(() async {
    if (_mode != CommissioningMode.outputs) return;
    final s = await _ble.setCommissioningOutput(index, on);
    if (mounted && _sameLink) _accept(s);
  });

  Future<bool> _finish() {
    final existing = _ending;
    if (existing != null) return existing;
    _timer?.cancel();
    final done = Completer<bool>();
    _ending = done.future;
    if (mounted) setState(() {});
    unawaited(() async {
      bool confirmed = false;
      try {
        await _polling;
        await _operation;
        if (_sameLink && (_active || _uncertain)) {
          final s = await _ble.endCommissioning();
          if (_sameLink && mounted) {
            setState(() {
              _snapshot = s; _mode = CommissioningMode.idle; _analog = null;
              _uncertain = false;
              _message = s.hold
                  ? tr('Test sona erdi. Cihaz STOP durumunda.',
                      'Test ended. Device is in STOP.')
                  : tr('Test başlatılmadı. Cihaz STOP durumunda.',
                      'Test did not start. Device is in STOP.');
            });
            confirmed = true;
          }
        } else if (!_active && !_uncertain) {
          confirmed = true;
        }
      } catch (_) {
        // Stop polling immediately. Disconnect as a second termination path;
        // hardware lease is the final fallback. Never indicate confirmed STOP.
        if (_sameLink) {
          try { await _ble.disconnect(); } catch (_) {}
        }
      } finally {
        if (!confirmed && mounted) {
          setState(() {
            _snapshot = null; _mode = CommissioningMode.idle;
            _uncertain = true;
            _message = tr('STOP doğrulanamadı. Test yenilenmiyor; bağlantıyı ve cihazı kontrol edin.',
                'STOP was not confirmed. Test is no longer renewed; check the device.');
          });
        }
        _ending = null;
        done.complete(confirmed);
        if (mounted) setState(() {});
      }
    }());
    return done.future;
  }

  Future<bool> _onBack() async {
    if (_leaving) return false;
    _leaving = true;
    _timer?.cancel();
    if (_active || _uncertain || _operation != null) await _finish();
    return true;
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState state) {
    if (state != AppLifecycleState.resumed) {
      _suspended = true;
      _timer?.cancel();
      if (_active || _operation != null) unawaited(_finish());
    } else {
      _suspended = false;
      if (mounted) setState(() {});
    }
  }

  @override
  void dispose() {
    _timer?.cancel();
    WidgetsBinding.instance.removeObserver(this);
    _ble.removeListener(_onBle);
    // No further keepalive can run after dispose. Fallback only; normal
    // navigation awaits _finish via WillPopScope.
    if (_active && _ending == null) {
      final pending = _operation;
      final poll = _polling;
      final connection = _connection;
      unawaited(() async {
        await poll;
        await pending;
        if (_ble.isConnected && identical(connection, _ble.connectedRx)) {
          try { await _ble.endCommissioning(); }
          catch (_) { try { await _ble.disconnect(); } catch (_) {} }
        }
      }());
    }
    super.dispose();
  }

  String _title(CommissioningMode mode) => switch (mode) {
    CommissioningMode.inputs => tr('Giriş Testi', 'Input Test'),
    CommissioningMode.outputs => tr('Çıkış Testi', 'Output Test'),
    CommissioningMode.program => tr('Program Testi', 'Program Test'),
    _ => tr('Cihaz Testi', 'Device Test'),
  };

  Widget _statePill(bool on) => Container(
    padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 5),
    decoration: BoxDecoration(
      color: on ? Colors.green.withValues(alpha: .14) : Theme.of(context).colorScheme.surfaceContainerHighest,
      borderRadius: BorderRadius.circular(8),
    ),
    child: Text(on ? 'ON' : 'OFF', style: TextStyle(
      color: on ? Colors.green : Theme.of(context).colorScheme.onSurfaceVariant,
      fontWeight: FontWeight.bold)),
  );

  Widget _section(String name, List<Widget> children) => Card(
    child: Padding(padding: const EdgeInsets.all(12), child: Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [Text(name, style: Theme.of(context).textTheme.titleMedium),
        const SizedBox(height: 8), ...children],
    )),
  );

  Widget _row(String pin, bool on, {Widget? trailing}) => Padding(
    padding: const EdgeInsets.symmetric(vertical: 5),
    child: Row(children: [
      SizedBox(width: 40, child: Text(pin, style: const TextStyle(fontWeight: FontWeight.w600))),
      _statePill(on), const Spacer(), if (trailing != null) trailing,
    ]),
  );

  Widget _modeCard(CommissioningMode mode, IconData icon, String subtitle) =>
      Card(child: ListTile(
        leading: Icon(icon, color: Theme.of(context).colorScheme.primary),
        title: Text(_title(mode), style: const TextStyle(fontWeight: FontWeight.w600)),
        subtitle: Text(subtitle), trailing: const Icon(Icons.chevron_right),
        enabled: _canAct && _ble.plcStatus == 'STOP' && _snapshot != null && _ble.manualMode == false,
        onTap: () => _start(mode),
      ));

  List<Widget> _activeContent(CommissioningSnapshot s) {
    final inputs = _ble.inputCount ?? 0, outputs = _ble.outputCount ?? 0;
    if (_mode == CommissioningMode.inputs) return [
      _section(tr('Fiziksel girişler', 'Physical inputs'), [
        for (var i = 0; i < inputs; i++) _row('I${i+1}', s.bit(s.physicalInputs, i)),
      ]),
    ];
    if (_mode == CommissioningMode.outputs) return [
      Text(tr('Gerçek röle çıkışları', 'Physical relay outputs'),
        style: TextStyle(color: Theme.of(context).colorScheme.error, fontWeight: FontWeight.bold)),
      _section(tr('Çıkışlar', 'Outputs'), [
        for (var i = 0; i < outputs; i++) _row('Q${i+1}', s.bit(s.physicalOutputs, i),
          trailing: Switch(value: s.bit(s.physicalOutputs, i),
            onChanged: _canAct ? (on) => _setOutput(i, on) : null)),
      ]),
    ];
    return [
      Card(child: Padding(padding: const EdgeInsets.all(12), child: Row(children: [
        const Icon(Icons.lock_outline), const SizedBox(width: 8),
        Expanded(child: Text(tr('Fiziksel çıkışlar kapalı. Program cihazda çalışıyor.',
          'Physical outputs are disabled. Program is running on the device.'))),
      ]))),
      _section(tr('Girişler', 'Inputs'), [
        for (var i = 0; i < inputs; i++) Padding(
          padding: const EdgeInsets.symmetric(vertical: 7),
          child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
            Row(children: [
              Text('I${i+1}', style: const TextStyle(fontWeight: FontWeight.bold)),
              const SizedBox(width: 10),
              Text(tr('Fiziksel', 'Physical')), const SizedBox(width: 6),
              _statePill(s.bit(s.physicalInputs, i)),
              const Spacer(), Text(tr('Motora', 'Engine')), const SizedBox(width: 6),
              _statePill(s.bit(s.effectiveInputs, i)),
            ]),
            const SizedBox(height: 5),
            SegmentedButton<int>(
              segments: [
                ButtonSegment(value: 0, label: Text(tr('Fiziksel', 'Physical'))),
                const ButtonSegment(value: 1, label: Text('OFF')),
                const ButtonSegment(value: 2, label: Text('ON')),
              ],
              selected: {s.source(i)}, showSelectedIcon: false,
              onSelectionChanged: _canAct ? (v) => _setInput(i, v.first) : null,
            ),
          ]),
        ),
      ]),
      if (_analog?.settings != null || (_analogSupported == true && _analog == null)) _analogCard(),
      _section(tr('Program çıkışları (sanal)', 'Program outputs (logical)'), [
        for (var i = 0; i < outputs; i++) _row('Q${i+1}', s.bit(s.logicalOutputs, i)),
      ]),
      _section(tr('Dahili röleler', 'Internal relays'), [
        Wrap(spacing: 6, runSpacing: 6, children: [
          for (var i = 0; i < 32; i++) Chip(
            label: Text('M${i+1}'),
            backgroundColor: s.bit(s.markers, i) ? Colors.green.withValues(alpha: .28) : null,
            avatar: Icon(Icons.circle, size: 10,
              color: s.bit(s.markers, i) ? Colors.green : Colors.grey),
          ),
        ]),
      ]),
    ];
  }

  @override
  Widget build(BuildContext context) {
    final s = _snapshot;
    return WillPopScope(onWillPop: _onBack, child: Scaffold(
      appBar: AppBar(title: Text(_title(_mode))),
      body: Center(child: ConstrainedBox(constraints: const BoxConstraints(maxWidth: 650),
        child: ListView(padding: const EdgeInsets.all(12), children: [
          Row(children: [
            Text(_sameLink ? _ble.plcStatus : tr('Bağlantı yok', 'Disconnected'),
              style: TextStyle(color: Theme.of(context).colorScheme.primary, fontWeight: FontWeight.bold)),
            const Spacer(),
            if (_busy) const SizedBox(width: 18, height: 18, child: CircularProgressIndicator(strokeWidth: 2)),
            if (!_active && !_uncertain) TextButton.icon(onPressed: _canAct ? _refreshInitial : null,
              icon: const Icon(Icons.refresh), label: Text(tr('Yenile', 'Refresh'))),
          ]),
          if (_message != null) Padding(padding: const EdgeInsets.symmetric(vertical: 8),
            child: Text(_message!, style: TextStyle(color: _uncertain || s == null
                ? Theme.of(context).colorScheme.error : Theme.of(context).colorScheme.primary))),
          if (!_active && !_uncertain) ...[
            if (_ble.plcStatus != 'STOP') OutlinedButton.icon(
              onPressed: _canAct && s != null ? _stopPlc : null,
              icon: const Icon(Icons.stop_circle_outlined), label: Text(tr('Cihazı durdur', 'Stop device'))),
            if (_ble.manualMode == true) Text(tr('Önce mevcut manuel kontrolü kapatın.',
                'Disable manual control first.')),
            _modeCard(CommissioningMode.inputs, Icons.input, tr('Bağlı girişleri kontrol et.', 'Check connected inputs.')),
            _modeCard(CommissioningMode.outputs, Icons.electrical_services, tr('Fiziksel röleleri tek tek dene.', 'Test real relays individually.')),
            _modeCard(CommissioningMode.program, Icons.rule, tr('Girişleri seç, program sonuçlarını izle.', 'Select inputs and monitor program results.')),
            if (s?.hold == true) Text(tr('Cihaz STOP durumunda kalır. Hazır olduğunda normal izleme ekranından RUN ver.',
                'Device stays in STOP. Use RUN in the normal monitor when ready.')),
          ],
          if (_active && s != null && s.mode == _mode && !_uncertain) ..._activeContent(s),
        ]),
      )),
      bottomNavigationBar: _active || _uncertain ? SafeArea(
        child: Padding(padding: const EdgeInsets.all(12), child: FilledButton.icon(
          onPressed: _ending != null ? null : () => _finish(),
          icon: const Icon(Icons.stop_circle_outlined),
          label: Text(tr('Testi bitir • STOP', 'End test • STOP')),
        )),
      ) : null,
    ));
  }
}
