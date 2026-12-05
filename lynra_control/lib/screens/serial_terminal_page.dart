
import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:flutter/material.dart';
import 'package:flutter_libserialport/flutter_libserialport.dart';

class SerialTerminalPage extends StatefulWidget {
  const SerialTerminalPage({super.key});

  @override
  State<SerialTerminalPage> createState() => _SerialTerminalPageState();
}

class _SerialTerminalPageState extends State<SerialTerminalPage> {
  List<String> _ports = [];
  String? _selectedPort;

  SerialPort? _port;
  SerialPortReader? _reader;
  StreamSubscription<Uint8List>? _subscription;

  final _command = TextEditingController();
  final _scroll = ScrollController();
  final _rule = TextEditingController(text: '1');
  final _action = TextEditingController(text: '1');
  final _cursor = TextEditingController(text: '0');
  final _offset = TextEditingController(text: '0');

  String _log = '';
  final StringBuffer _pendingLog = StringBuffer();
  Timer? _logTimer;
  static const int _maxLogChars = 65536;
  bool _reading = false;
  int _received = 0, _total = 0;
  Uint8List? _verifiedProgram;
  Completer<String>? _reply;
  String _replyPrefix = 'OK';
  String _rxLine = '';
  String? _model;
  int _inputCount = 0, _outputCount = 0;
  Timer? _statusTimer;
  bool _quietState = false, _quietIo = false;
  bool _polling = false;
  bool _multiReply = false;
  bool _manualPending = false;
  Timer? _manualTimer;
  DateTime _nextPoll = DateTime.fromMillisecondsSinceEpoch(0);
  String? _state;
  bool? _manual;
  int? _inputs, _outputs;
  DateTime? _lastIo, _lastState;
  bool _disposing = false;
  bool _disconnecting = false;
  bool get _ready => _connected && !_reading && !_disconnecting && !_disposing && !_polling && !_multiReply && !_manualPending && _reply == null;

  bool get _uiReady => _connected && !_reading && !_disconnecting && !_disposing && !_multiReply && !_manualPending && (_polling || _reply == null);
  bool _queued = false;

  Future<void> _afterPoll(void Function() action) async {
    if (!_uiReady || _queued) return;
    final port = _port;
    _queued = true;
    try {
      while (_polling && identical(port, _port) && !_disposing) {
        await Future<void>.delayed(const Duration(milliseconds: 10));
      }
      if (identical(port, _port) && _ready) action();
    } finally {
      _queued = false;
    }
  }

  void _receive(Uint8List data) {
    if (_disposing || _disconnecting) return;
    final text = ascii.decode(data, allowInvalid: true);

    for (final c in text.codeUnits) {
      if (c == 13 || c == 10) {
        final line = _rxLine;
        _rxLine = '';
        if (line.isNotEmpty) {
          final silent = (_quietState && line.startsWith('OK STATE=')) ||
              (_quietIo && line.startsWith('OK IN=') && line.contains(' MANUAL='));
          if (line.startsWith('OK STATE=')) _quietState = false;
          if (line.startsWith('OK IN=') && line.contains(' MANUAL=')) _quietIo = false;
          if (!silent) _appendLog('$line\n');
        }
        if (_multiReply && (line == 'END' || line.startsWith('END NEXT=') || line.startsWith('ERR'))) {
          if (mounted) setState(() => _multiReply = false);
        }
        if (_manualPending && (line.startsWith('OK') || line.startsWith('ERR'))) {
          _manualTimer?.cancel();
          if (mounted) setState(() => _manualPending = false);
        }
        _parseDeviceInfo(line);
        _parseStatus(line);
        final reply = _reply;
        if (reply != null && !reply.isCompleted &&
            (line.startsWith('ERR') || line.startsWith(_replyPrefix))) {
          reply.complete(line);
        }
      } else {
        _rxLine += String.fromCharCode(c);
        if (_rxLine.length > 4096) _rxLine = '';
      }
    }
  }

  void _parseDeviceInfo(String line) {
    final match = RegExp(r'^OK MODEL=(\S+).* INPUTS=([0-9]+) OUTPUTS=([0-9]+)$').firstMatch(line);
    if (match == null || !mounted || _disposing || _disconnecting) return;
    final inputs = int.tryParse(match.group(2)!);
    final outputs = int.tryParse(match.group(3)!);
    if (inputs == null || outputs == null || inputs > 32 || outputs > 32) return;
    if (_model == match.group(1) && _inputCount == inputs && _outputCount == outputs) return;
    setState(() {
      _model = match.group(1);
      _inputCount = inputs;
      _outputCount = outputs;
    });
  }

  void _parseStatus(String line) {
    if (!mounted || _disposing || _disconnecting) return;
    final state = RegExp(r'^OK STATE=(STOP|RUN|PROGRAMMING)$').firstMatch(line);
    final io = RegExp(r'^OK IN=0x([0-9A-Fa-f]{8}) OUT=0x([0-9A-Fa-f]{8}) MANUAL=([01]) TIME_MS=[0-9]+$').firstMatch(line);
    if (state != null) {
      _lastState = DateTime.now();
      if (_state != state.group(1)) setState(() => _state = state.group(1));
    } else if (io != null) {
      final inputs = int.parse(io.group(1)!, radix: 16);
      final outputs = int.parse(io.group(2)!, radix: 16);
      final manual = io.group(3) == '1';
      _lastIo = DateTime.now();
      if (_inputs != inputs || _outputs != outputs || _manual != manual) {
        setState(() { _inputs = inputs; _outputs = outputs; _manual = manual; });
      }
    }
  }

  Future<void> _pollStatus() async {
    if (!_ready || _queued || DateTime.now().isBefore(_nextPoll)) return;
    final now = DateTime.now();
    if ((_lastIo != null && now.difference(_lastIo!).inSeconds >= 3) ||
        (_lastState != null && now.difference(_lastState!).inSeconds >= 3)) {
      setState(() {
        if (_lastIo != null && now.difference(_lastIo!).inSeconds >= 3) {
          _inputs = _outputs = null; _manual = null; _lastIo = null;
        }
        if (_lastState != null && now.difference(_lastState!).inSeconds >= 3) {
          _state = null; _lastState = null;
        }
      });
    }
    final port = _port;
    _polling = true;
    try {
      await _request('GET STATE', quiet: true);
      if (identical(port, _port) && !_disconnecting && !_disposing) {
        await _request('GET IO', quiet: true);
      }
    } catch (e) {
      _appendLog('[STATUS ERROR] $e\n');
    } finally {
      _polling = false;
      if (mounted && !_disposing && !_connected) setState(() {});
    }
  }

  Future<String> _request(String command, {bool quiet = false}) async {
    if (_reply != null) throw StateError('Request busy');
    final reply = Completer<String>();
    _replyPrefix = switch (command) {
      'GET PROGRAM INFO' => 'OK SIZE=',
      'GET STATE' => 'OK STATE=',
      'GET IO' => 'OK IN=',
      'GET INFO' => 'OK MODEL=',
      _ => 'OK OFFSET=',
    };
    _quietState = quiet && command == 'GET STATE';
    _quietIo = quiet && command == 'GET IO';
    _reply = reply;
    try {
      if (!_sendCommand(command, automatic: true, quiet: quiet)) {
        throw Exception('Send failed');
      }
      final line = await reply.future.timeout(const Duration(seconds: 3));
      if (line.startsWith('ERR')) throw Exception(line);
      return line;
    } finally {
      if (identical(_reply, reply)) _reply = null;
      _quietState = _quietIo = false;
    }
  }

  int _crc32(List<int> bytes) {
    var crc = 0xFFFFFFFF;
    for (final b in bytes) {
      crc ^= b;
      for (var i = 0; i < 8; i++) {
        crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320 : 0);
      }
    }
    return (crc ^ 0xFFFFFFFF) & 0xFFFFFFFF;
  }

  Future<void> _readProgram() async {
    if (!_ready) return;
    setState(() {
      _reading = true;
      _received = _total = 0;
      _verifiedProgram = null;
    });
    try {
      final info = await _request('GET PROGRAM INFO');
      final m = RegExp(r'^OK SIZE=([0-9]+) CRC=([0-9A-Fa-f]{8})$').firstMatch(info);
      if (m == null) throw Exception('Invalid program info');
      final size = int.parse(m.group(1)!);
      final crc = int.parse(m.group(2)!, radix: 16);
      if (size <= 0 || size > 32768) throw Exception('Invalid program size');
      if (!mounted || _disposing) return;
      setState(() => _total = size);
      final bytes = BytesBuilder(copy: false);
      while (bytes.length < size) {
        final offset = bytes.length;
        final line = await _request('GET PROGRAM DATA $offset');
        final chunk = RegExp(r'^OK OFFSET=([0-9]+) COUNT=([0-9]+) DATA=([0-9A-Fa-f]+)$').firstMatch(line);
        if (chunk == null) throw Exception('Invalid program data');
        final count = int.parse(chunk.group(2)!);
        final hex = chunk.group(3)!;
        final expected = size - offset > 200 ? 200 : size - offset;
        if (int.parse(chunk.group(1)!) != offset || count != expected || hex.length != count * 2) {
          throw Exception('Invalid offset or count');
        }
        bytes.add(List<int>.generate(count, (i) => int.parse(hex.substring(i * 2, i * 2 + 2), radix: 16)));
        if (!mounted || _disposing) return;
        setState(() => _received = bytes.length);
      }
      final result = bytes.takeBytes();
      if (result.length != size || _crc32(result) != crc) throw Exception('CRC32 mismatch');
      jsonDecode(utf8.decode(result));
      if (!mounted || _disposing) return;
      setState(() => _verifiedProgram = result);
      _appendLog('\n[PROGRAM OK] $size bytes, CRC32 verified\n');
    } catch (e) {
      _appendLog('\n[PROGRAM ERROR] $e\n');
    } finally {
      if (mounted && !_disposing) setState(() => _reading = false);
    }
  }

  Future<void> _saveProgram() async {
    final bytes = _verifiedProgram;
    if (bytes == null || _reading) return;
    final controller = TextEditingController(text: '${Directory.current.path}${Platform.pathSeparator}lynra_program.json');
    final path = await showDialog<String>(context: context, builder: (context) => AlertDialog(
      title: const Text('Save program JSON'),
      content: TextField(controller: controller, decoration: const InputDecoration(labelText: 'Full file path')),
      actions: [
        TextButton(onPressed: () => Navigator.pop(context), child: const Text('Cancel')),
        FilledButton(onPressed: () => Navigator.pop(context, controller.text.trim()), child: const Text('Save')),
      ],
    ));
    // Dispose after the dialog route has finished its closing animation.
    Future<void>.delayed(const Duration(milliseconds: 500), controller.dispose);
    if (path == null || path.isEmpty || !mounted || _disposing) return;
    try {
      final file = File(path);
      if (await file.exists()) {
        _appendLog('\n[SAVE ERROR] File already exists; choose another path.\n');
        return;
      }
      await file.writeAsBytes(bytes, flush: true);
      _appendLog('\n[SAVED] ${file.path}\n');
    } catch (e) {
      _appendLog('\n[SAVE ERROR] $e\n');
    }
  }


  bool get _connected => _port != null;

  @override
  void initState() {
    super.initState();
    _refreshPorts();
    _logTimer = Timer.periodic(const Duration(milliseconds: 250), (_) => _flushLog());
  }

  void _refreshPorts() {
    setState(() {
      _ports = SerialPort.availablePorts;

      if (!_ports.contains(_selectedPort)) {
        _selectedPort = _ports.isNotEmpty ? _ports.first : null;
      }
    });
  }

  void _appendLog(String text) {
    if (!mounted || _disposing) return;
    _pendingLog.write(text);
  }

  void _flushLog() {
    if (!mounted || _disposing || _pendingLog.isEmpty) return;
    var next = _log + _pendingLog.toString();
    _pendingLog.clear();
    if (next.length > _maxLogChars) {
      final cut = next.length - _maxLogChars;
      final newline = next.indexOf('\n', cut);
      next = next.substring(newline >= 0 ? newline + 1 : cut);
    }
    setState(() => _log = next);
    WidgetsBinding.instance.addPostFrameCallback((_) {
      if (mounted && !_disposing && _scroll.hasClients) {
        _scroll.jumpTo(_scroll.position.maxScrollExtent);
      }
    });
  }

  Future<void> _connect() async {
    if (_selectedPort == null || _connected || _disconnecting || _disposing) return;

    final port = SerialPort(_selectedPort!);

    try {
      if (!port.openReadWrite()) {
        throw Exception(SerialPort.lastError);
      }

      final config = port.config;

      // The port owns this config and disposes it in port.dispose().
      config.baudRate = 115200;
      config.bits = 8;
      config.stopBits = 1;
      config.parity = SerialPortParity.none;
      config.setFlowControl(SerialPortFlowControl.none);

      port.config = config;

      _port = port;
      _reader = SerialPortReader(port);

      _subscription = _reader!.stream.listen(
        (data) {
          _receive(data);
        },
        onError: (Object error) {
          if (_disposing || _disconnecting) return;
          _appendLog('\n[RX ERROR] $error\n');
          final reply = _reply;
          if (reply != null && !reply.isCompleted) reply.completeError(error);
        },
      );

      if (mounted && !_disposing) setState(() {});
      _appendLog('[CONNECTED] $_selectedPort\n');
      await _request('GET INFO');
      if (!identical(_port, port) || _disposing) return;
      unawaited(_pollStatus());
      _statusTimer = Timer.periodic(const Duration(seconds: 1), (_) => _pollStatus());
    } catch (e) {
      if (identical(_port, port)) {
        await _disconnect();
      } else {
        if (port.isOpen) port.close();
        port.dispose();
      }
      _appendLog('[ERROR] $e\n');
    }
  }

  Future<void> _disconnect({bool silent = false}) async {
    if (_disconnecting) return;
    _disconnecting = true;
    _statusTimer?.cancel();
    _statusTimer = null;
    _multiReply = false;
    _manualPending = false;
    _manualTimer?.cancel();
    _quietState = _quietIo = false;
    _state = null; _manual = null; _inputs = _outputs = null;
    _lastIo = _lastState = null;
    final reply = _reply;
    if (reply != null && !reply.isCompleted) {
      reply.completeError(StateError('Disconnected'));
    }
    _rxLine = '';
    final subscription = _subscription;
    final reader = _reader;
    final port = _port;
    _subscription = null;
    _reader = null;
    _port = null;
    _model = null;
    _inputCount = _outputCount = 0;
    if (mounted && !_disposing) setState(() {});

    try {
      await subscription?.cancel();
      reader?.close();
      if (port != null) {
        if (port.isOpen) port.close();
        port.dispose();
      }
      if (!silent) _appendLog('\n[DISCONNECTED]\n');
    } catch (e) {
      if (!silent) _appendLog('\n[DISCONNECT ERROR] $e\n');
    } finally {
      _disconnecting = false;
      if (mounted && !_disposing) setState(() {});
    }
  }

  void _send() {
    final command = _command.text.trim();
    unawaited(_afterPoll(() { if (_sendCommand(command)) _command.clear(); }));
  }

  bool _sendCommand(String command, {bool automatic = false, bool quiet = false}) {

    if (!_connected || _disconnecting || _disposing || command.isEmpty || (!automatic && !_ready)) return false;
    if (!automatic) _nextPoll = DateTime.now().add(const Duration(milliseconds: 750));

    if (!quiet && command == 'GET STATE') _quietState = false;
    if (!quiet && command == 'GET IO') _quietIo = false;
    try {
      final data = Uint8List.fromList(
        ascii.encode('$command\r\n'),
      );

      var written = 0;
      final watch = Stopwatch()..start();
      while (written < data.length && watch.elapsedMilliseconds < 250) {
        final n = _port!.write(Uint8List.sublistView(data, written), timeout: 50);
        if (n < 0) throw Exception(SerialPort.lastError);
        if (n == 0) continue;
        written += n;
      }

      if (!quiet) _appendLog('\nTX > $command\n');

      if (written != data.length) {
        _appendLog('[ERROR] Incomplete write\n');
        return false;
      }
      if (!automatic && (command == 'GET ACTION ALL' || command.startsWith('GET EVENTS '))) {
        setState(() => _multiReply = true);
      } else if (!automatic) {
        setState(() => _manualPending = true);
      }
      if (!automatic) {
        _manualTimer?.cancel();
        _manualTimer = Timer(const Duration(seconds: 3), () {
          if (mounted && !_disposing) setState(() {
            _manualPending = false;
            _multiReply = false;
          });
        });
      }
      return true;
    } catch (e) {
      _appendLog('[TX ERROR] $e\n');
      return false;
    }
  }

  @override
  void dispose() {
    _disposing = true;
    _logTimer?.cancel();
    _pendingLog.clear();
    unawaited(_disconnect(silent: true));
    _command.dispose();
    _scroll.dispose();
    _rule.dispose();
    _action.dispose();
    _cursor.dispose();
    _offset.dispose();
    super.dispose();
  }

  Widget _quick(String command, {String? label, bool? active, bool enabled = true}) {
    final selected = active ?? (switch (command) {
      'RUN' => _state == 'RUN',
      'STOP' => _state == 'STOP',
      'MANUAL ON' => _manual == true,
      'MANUAL OFF' => _manual == false,
      _ => false,
    });
    final color = command == 'STOP' ? Colors.redAccent :
        command.startsWith('MANUAL') ? Colors.orange : Colors.teal;
    return OutlinedButton(
      style: selected ? OutlinedButton.styleFrom(
        backgroundColor: color.withValues(alpha: .25),
        disabledBackgroundColor: color.withValues(alpha: .25),
        foregroundColor: color, disabledForegroundColor: color,
        side: BorderSide(color: color),
      ) : null,
      onPressed: _uiReady && enabled ? () => unawaited(_afterPoll(() {
        if (!command.startsWith('SET ') || _manual == true) _sendCommand(command);
      })) : null,
      child: Text(label ?? command),
    );
  }

  Widget _number(TextEditingController controller, String label) {
    return SizedBox(
      width: 110,
      child: TextField(
        controller: controller,
        enabled: _uiReady,
        keyboardType: TextInputType.number,
        decoration: InputDecoration(labelText: label, isDense: true,
          border: const OutlineInputBorder()),
      ),
    );
  }

  void _parameterCommand(String prefix, List<TextEditingController> fields,
      int min, int max) {
    final values = <int>[];
    for (final field in fields) {
      final raw = field.text.trim();
      final value = int.tryParse(raw);
      if (!RegExp(r'^[0-9]+$').hasMatch(raw) ||
          value == null || value < min || value > max) {
        _appendLog('\n[ERROR] Invalid parameter ($min–$max)\n');
        return;
      }
      values.add(value);
    }
    _sendCommand('$prefix ${values.join(' ')}');
  }

  Widget _parameterButton(String label, List<TextEditingController> fields,
      int min, int max) {
    return OutlinedButton(
      onPressed: _uiReady
          ? () => unawaited(_afterPoll(() => _parameterCommand(label, fields, min, max))) : null,
      child: Text(label),
    );
  }

  Widget _ioButtons(String prefix, int count) {
    final mask = prefix == 'I' ? _inputs : _outputs;
    return Wrap(spacing: 12, runSpacing: 4, children: [
      for (var i = 1; i <= count; i++)
        Row(mainAxisSize: MainAxisSize.min, children: [
          Text('$prefix$i  '),
          _quick('SET $prefix$i 1', label: 'ON', enabled: _manual == true,
              active: mask != null && (mask & (1 << (i - 1))) != 0),
          const SizedBox(width: 4),
          _quick('SET $prefix$i 0', label: 'OFF', enabled: _manual == true,
              active: mask != null && (mask & (1 << (i - 1))) == 0),
        ]),
    ]);
  }

  Widget _quickPanel() {
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Wrap(spacing: 8, runSpacing: 4, children: [
          for (final cmd in ['GET INFO', 'GET STATE', 'GET IO', 'GET RULES',
            'GET ACTION ALL', 'GET PROGRAM INFO', 'RUN', 'STOP',
            'MANUAL ON', 'MANUAL OFF']) _quick(cmd),
          FilledButton(onPressed: _uiReady ? () => unawaited(_afterPoll(() { unawaited(_readProgram()); })) : null, child: const Text('READ PROGRAM')),
          OutlinedButton(onPressed: !_reading && _verifiedProgram != null ? _saveProgram : null, child: const Text('SAVE JSON')),
        ]),
        const SizedBox(height: 8),
        if (_model != null) ...[
          Text('$_model • $_inputCount inputs / $_outputCount outputs • ${_state ?? '—'} • MANUAL ${_manual == null ? '—' : _manual! ? 'ON' : 'OFF'}'),
          const SizedBox(height: 4),
          _ioButtons('I', _inputCount),
          const SizedBox(height: 4),
          _ioButtons('Q', _outputCount),
        ] else if (_connected)
          const Text('Waiting for GET INFO...'),
        const SizedBox(height: 8),
        Wrap(spacing: 16, runSpacing: 8, children: [
          Row(mainAxisSize: MainAxisSize.min, children: [
            _number(_rule, 'Rule'), const SizedBox(width: 4),
            _number(_action, 'Action'), const SizedBox(width: 4),
            _parameterButton('GET ACTION', [_rule, _action], 1, 256),
          ]),
          Row(mainAxisSize: MainAxisSize.min, children: [
            _number(_cursor, 'Cursor'), const SizedBox(width: 4),
            _parameterButton('GET EVENTS', [_cursor], 0, 4294967295),
          ]),
          Row(mainAxisSize: MainAxisSize.min, children: [
            _number(_offset, 'Offset'), const SizedBox(width: 4),
            _parameterButton('GET PROGRAM DATA', [_offset], 0, 4294967295),
          ]),
        ]),
      ],
    );
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(
        title: const Text('Lynra Serial Terminal'),
      ),
      body: Padding(
        padding: const EdgeInsets.all(16),
        child: Column(
          children: [
            Row(
              children: [
                DropdownButton<String>(
                  value: _selectedPort,
                  hint: const Text('COM Port'),
                  items: _ports.map((port) {
                    return DropdownMenuItem(
                      value: port,
                      child: Text(port),
                    );
                  }).toList(),
                  onChanged: _connected || _disconnecting
                      ? null
                      : (value) {
                          setState(() {
                            _selectedPort = value;
                          });
                        },
                ),
                IconButton(
                  tooltip: 'Refresh ports',
                  onPressed: _connected || _disconnecting ? null : _refreshPorts,
                  icon: const Icon(Icons.refresh),
                ),
                const SizedBox(width: 16),
                const Text('115200 / 8N1'),
                const SizedBox(width: 16),
                FilledButton(
                  onPressed: _reading || _disconnecting || (!_connected && (_polling || _reply != null)) ? null : _connected
                      ? () => _disconnect()
                      : _selectedPort != null
                          ? _connect
                          : null,
                  child: Text(
                    _disconnecting ? 'Disconnecting...' : _connected ? 'Disconnect' : 'Connect',
                  ),
                ),
                const Spacer(),
                TextButton(
                  onPressed: () {
                    _pendingLog.clear();
                    setState(() => _log = '');
                  },
                  child: const Text('Clear'),
                ),
              ],
            ),
            const SizedBox(height: 12),
            Flexible(
              flex: 1,
              child: SingleChildScrollView(child: _quickPanel()),
            ),
            const SizedBox(height: 12),
            if (_reading || _total > 0) ...[
              LinearProgressIndicator(value: _total == 0 ? null : _received / _total),
              Text('$_received / $_total bytes${_total > 0 ? " (${(_received * 100 / _total).floor()}%)" : ""}'),
              const SizedBox(height: 8),
            ],
            Expanded(
              flex: 2,
              child: Container(
                width: double.infinity,
                padding: const EdgeInsets.all(12),
                decoration: BoxDecoration(
                  color: const Color(0xFF101418),
                  border: Border.all(color: Colors.white24),
                  borderRadius: BorderRadius.circular(6),
                ),
                child: SingleChildScrollView(
                  controller: _scroll,
                  child: SelectableText(
                    _log,
                    style: const TextStyle(
                      fontFamily: 'Consolas',
                      fontSize: 14,
                      color: Color(0xFF9DE8AE),
                    ),
                  ),
                ),
              ),
            ),
            const SizedBox(height: 12),
            Row(
              children: [
                Expanded(
                  child: TextField(
                    controller: _command,
                    enabled: _uiReady,
                    onSubmitted: (_) => _send(),
                    decoration: const InputDecoration(
                      hintText: 'Enter command...',
                      border: OutlineInputBorder(),
                    ),
                  ),
                ),
                const SizedBox(width: 12),
                FilledButton(
                  onPressed: _uiReady ? _send : null,
                  child: const Text('Send'),
                ),
              ],
            ),
          ],
        ),
      ),
    );
  }
}
