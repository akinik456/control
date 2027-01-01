import 'dart:io';
import '/services/lynra_plc_ffi.dart';
import 'package:flutter/material.dart';
import 'package:firebase_core/firebase_core.dart';
import 'package:firebase_auth/firebase_auth.dart';
import 'firebase_options.dart';

import 'l10n/app_localizations.dart';
import 'core/theme/app_colors.dart';
import 'core/theme/app_preferences.dart';
import 'core/theme/app_theme.dart';
import 'screens/program_editor_page.dart';
import 'screens/received_programs_page.dart';
import 'screens/live_monitor_page.dart';
import 'screens/commissioning_page.dart';
import 'screens/auth_page.dart';
import 'screens/serial_terminal_page.dart';
import 'screens/modbus_master_page.dart';
import 'services/lynra_ble_service.dart';
import 'screens/ble_connection_page.dart';
import 'screens/device_settings_page.dart';
import 'screens/io_settings_page.dart';
import 'screens/cloud_devices_page.dart';
import 'models/control_program.dart';

Future<void> main() async {
  WidgetsFlutterBinding.ensureInitialized();
  await Firebase.initializeApp(
    options: DefaultFirebaseOptions.currentPlatform,
  );
LynraPlcFfi().printStructSizes();

  await AppPreferences.instance.load();
  // Şimdilik uygulama Türkçe başlasın; dil seçimi korunur.
  await AppPreferences.instance.setLanguage('tr');

  runApp(const LynraControlApp());
}

class LynraControlApp extends StatelessWidget {
  const LynraControlApp({super.key});

  @override
  Widget build(BuildContext context) {
    return ListenableBuilder(
      listenable: AppPreferences.instance,
      builder: (context, child) {
        return MaterialApp(
          title: '',
          debugShowCheckedModeBanner: false,
          theme: AppTheme.data,
          locale: Locale(AppPreferences.instance.languageCode),
          localizationsDelegates:
              AppLocalizations.localizationsDelegates,
          supportedLocales: AppLocalizations.supportedLocales,
          home: const HomePage(),
        );
      },
    );
  }
}

class HomePage extends StatelessWidget {
  const HomePage({super.key});

  @override
  Widget build(BuildContext context) {
	    final prefs = AppPreferences.instance;
    final isTurkish = prefs.isTurkish;

    return Scaffold(
      appBar: AppBar(
        leading: IconButton(
          tooltip: isTurkish ? 'Hesabım' : 'My Account',
          icon: const Icon(Icons.account_circle_outlined),
          onPressed: () => Navigator.push(
            context,
            MaterialPageRoute(builder: (_) => const AuthPage()),
          ),
        ),
        actions: [
          IconButton(
            tooltip: isTurkish ? 'Tema değiştir' : 'Change theme',
            icon: Icon(
              prefs.isDark
                  ? Icons.light_mode_outlined
                  : Icons.dark_mode_outlined,
            ),
            onPressed: () {
              prefs.setDark(!prefs.isDark);
            },
          ),
          PopupMenuButton<String>(
            tooltip: isTurkish ? 'Dil seçimi' : 'Language',
            icon: const Icon(Icons.language),
            onSelected: prefs.setLanguage,
            itemBuilder: (context) => const [
              PopupMenuItem(
                value: 'tr',
                child: Text('Türkçe'),
              ),
              PopupMenuItem(
                value: 'en',
                child: Text('English'),
              ),
            ],
          ),
        ],
      ),
      bottomNavigationBar: SafeArea(
        top: false,
        child: Padding(
          padding: const EdgeInsets.fromLTRB(24, 6, 24, 8),
          child: StreamBuilder<User?>(
            stream: FirebaseAuth.instance.authStateChanges(),
            initialData: FirebaseAuth.instance.currentUser,
            builder: (context, snapshot) {
              final user = snapshot.data;
              final accountName = user?.displayName?.trim().isNotEmpty == true
                  ? user!.displayName!
                  : user?.email ?? (isTurkish ? 'Yerel Kullanım' : 'Local Mode');
              return Text(
                accountName,
                textAlign: TextAlign.center,
                maxLines: 1,
                overflow: TextOverflow.ellipsis,
                style: Theme.of(context).appBarTheme.titleTextStyle ??
                    Theme.of(context).textTheme.titleLarge?.copyWith(
                      color: AppColors.primary,
                      fontWeight: FontWeight.bold,
                    ),
              );
            },
          ),
        ),
      ),
      body: LayoutBuilder(
        builder: (context, constraints) => SingleChildScrollView(
          child: Center(
            child: ConstrainedBox(
              constraints: BoxConstraints(
                maxWidth: 440,
                minHeight: constraints.maxHeight,
              ),
              child: Padding(
                padding: const EdgeInsets.fromLTRB(24, 8, 24, 12),
                child: Column(
              mainAxisAlignment: MainAxisAlignment.start,
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                Icon(
                  Icons.settings_input_component_outlined,
                  size: 48,
                  color: AppColors.primary,
                ),
                const SizedBox(height: 4),
                Text(
                  'LynraControl',
                  textAlign: TextAlign.center,
                  style: Theme.of(context).textTheme.titleLarge?.copyWith(
                    color: AppColors.textPrimary,
                    fontWeight: FontWeight.bold,
                  ),
                ),
                const SizedBox(height: 64),
                ListenableBuilder(
  listenable: LynraBleService.instance,
  builder: (context, _) {
    final ble = LynraBleService.instance;

    return Container(
      padding: const EdgeInsets.all(8),
      decoration: BoxDecoration(
        color: Theme.of(context)
            .colorScheme.primary.withValues(alpha: 0.06),
        borderRadius: BorderRadius.circular(12),
        border: Border.all(
          color: Theme.of(context)
              .colorScheme.primary.withValues(alpha: 0.20),
        ),
      ),
      child: Row(
        children: [
          Icon(
            Icons.bluetooth,
            color: ble.isConnected ? Colors.green : Colors.grey,
          ),
          const SizedBox(width: 8),
          Expanded(
            child: Text(
              ble.isConnected
                  ? 'LynraControl'
                  : isTurkish
                      ? 'Cihaz bağlı değil'
                      : 'No device connected',
            ),
          ),
          TextButton(
            onPressed: ble.connecting || ble.commandBusy
                ? null
                : () async {
                    if (ble.isConnected) {
                      await ble.disconnect();
                    } else {
                      Navigator.push(
                        context,
                        MaterialPageRoute(
                          builder: (_) => const BleConnectionPage(
  connectionOnly: true,
),
                        ),
                      );
                    }
                  },
            child: Text(
              ble.isConnected
                  ? (isTurkish ? 'Bağlantıyı Kes' : 'Disconnect')
                  : (isTurkish ? 'Bağlan' : 'Connect'),
            ),
          ),
        ],
      ),
    );
  },
),
const SizedBox(height: 12),
                FilledButton.icon(
                  onPressed: () => Navigator.push(
                    context,
                    MaterialPageRoute(
                      builder: (_) => const ProgramEditorPage(retainDraft: true),
                    ),
                  ),
                  icon: const Icon(Icons.edit_note),
                  label: Text(isTurkish ? 'Program Editörü' : 'Program Editor'),
                ),
                const SizedBox(height: 8),
                OutlinedButton.icon(
                  onPressed: () => Navigator.push(
                    context,
                    MaterialPageRoute(
                      builder: (_) => const ProgramEditorPage(
                        operationsOnly: true,
                        retainDraft: true,
                      ),
                    ),
                  ),
                  icon: const Icon(Icons.folder_open_outlined),
                  label: Text(isTurkish ? 'Program İşlemleri' : 'Program Operations'),
                ),
                ReceivedProgramsButton(isTurkish: isTurkish),
                const SizedBox(height: 8),
								OutlinedButton.icon(
									onPressed: () {
										Navigator.push(
											context,
											MaterialPageRoute(
												builder: (_) => const LiveMonitorPage(),
											),
										);
									},
									icon: const Icon(Icons.monitor_heart_outlined),
									label: Text(isTurkish ? 'Bluetooth ile Cihazı İzle' : 'Monitor Device'),
								),
                const SizedBox(height: 8),
                OutlinedButton.icon(
                  icon: const Icon(Icons.fact_check_outlined),
                  label: Text(isTurkish ? 'Cihaz Testi' : 'Device Test'),
                  onPressed: () async {
                    final ble = LynraBleService.instance;
                    if (!ble.isConnected) {
                      await Navigator.push(context, MaterialPageRoute(builder: (_) =>
                        const BleConnectionPage(connectionOnly: true, returnOnConnect: true)));
                    }
                    if (!context.mounted || !ble.isConnected) return;
                    await Navigator.push(context, MaterialPageRoute(builder: (_) =>
                      const CommissioningPage()));
                  },
                ),
                const SizedBox(height: 8),
OutlinedButton.icon(
  onPressed: () async {
    final uid = FirebaseAuth.instance.currentUser?.uid;
    final program = await Navigator.of(context).push<ControlProgram>(
      MaterialPageRoute<ControlProgram>(
        builder: (_) => const CloudDevicesPage(),
      ),
    );
    if (!context.mounted || program == null || uid == null ||
        FirebaseAuth.instance.currentUser?.uid != uid) return;
    await ProgramEditorPage.openReceivedProgram(context, program, expectedUid: uid);
  },
  icon: const Icon(Icons.devices_outlined),
  label: Text(
    isTurkish ? 'Buluttan Cihazı İzle' : 'My Devices',
  ),
),
								
								
								const SizedBox(height: 8),
								OutlinedButton.icon(
									onPressed: () async {
										final ble = LynraBleService.instance;

										if (!ble.isConnected) {
											await Navigator.push(
												context,
												MaterialPageRoute(
													builder: (_) => const BleConnectionPage(
										connectionOnly: true,
										returnOnConnect: true,
									),
												),
											);
										}

										if (!context.mounted || !ble.isConnected) return;

										Navigator.push(
											context,
											MaterialPageRoute(
												builder: (_) => const IoSettingsPage(),
											),
										);
									},
									
									label: Text(
										isTurkish ? 'I/O - Giriş/Çıkış Ayarları' : 'I/O Settings',
									),
								),
								
                const SizedBox(height: 8),
								OutlinedButton.icon(
									onPressed: () async {
  final ble = LynraBleService.instance;

  if (!ble.isConnected) {
    await Navigator.push(
      context,
      MaterialPageRoute(
        builder: (_) => const BleConnectionPage(
  connectionOnly: true,
  returnOnConnect: true,
),
      ),
    );
  }

  if (!context.mounted || !ble.isConnected) return;

  Navigator.push(
    context,
    MaterialPageRoute(
      builder: (_) => const DeviceSettingsPage(),
    ),
  );
},
									icon: const Icon(Icons.settings_outlined),
									label: Text(
										isTurkish ? 'Cihaz Ayarları' : 'Device Settings',
									),
								),
								
                if (Platform.isWindows) ...[
                  const SizedBox(height: 8),
                  OutlinedButton.icon(
                    onPressed: () => Navigator.push(
                      context,
                      MaterialPageRoute(
                        builder: (_) => const SerialTerminalPage(),
                      ),
                    ),
                    icon: const Icon(Icons.terminal),
                    label: const Text('RS232 Terminal'),
                  ),
                  const SizedBox(height: 8),
                  OutlinedButton.icon(
                    onPressed: () => Navigator.push(context, MaterialPageRoute(builder: (_) => const ModbusMasterPage())),
                    icon: const Icon(Icons.settings_ethernet),
                    label: const Text('Modbus RTU Master'),
                  ),
                ],
								StreamBuilder<User?>(
									stream: FirebaseAuth.instance.authStateChanges(),
									initialData: FirebaseAuth.instance.currentUser,
									builder: (context, snapshot) {
										if (snapshot.data != null) {
											return const SizedBox.shrink();
										}

										return Padding(
											padding: const EdgeInsets.only(top: 12),
											child: Text(
												isTurkish
														? 'Hesap oluşturmadan da cihazınızı kullanabilir, program oluşturabilir ve test edebilirsiniz.\n\n'
															'Programlarınızı bulutta saklamak ve cihazlarınızı uzaktan izlemek için hesap oluşturun.'
														: 'You can use your device, create and test programs without an account.\n\n'
															'Create an account to store your programs in the cloud and monitor your devices remotely.',
												textAlign: TextAlign.center,
												style: TextStyle(
													color: AppColors.textSecondary,
													fontSize: 13,
												),
											),
										);
									},
								),
                  ],
                ),
              ),
            ),
          ),
        ),
      ),
    );
  }
}
