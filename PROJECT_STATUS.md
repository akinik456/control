# LynraControl — PROJECT STATUS

Son güncelleme: 7 Aralık 2026

## Ürün kapsamı
- Dijital I/O akıllı röle; ladder ve analog I/O mevcut kapsam dışında.
- ESP32-S3-WROOM-1-N16R8 referans PCB modülü; LC-4DI-4DO prototipi 4DI/4DO.
- Flutter Android ve Windows; ortak C motoru korunacak.
- BLE ve RS232 yerel erişim; bulutta izleme ve izinli manuel I/O kontrolü. Buluttan program yükleme, OTA, RUN/STOP ve konfigürasyon değişikliği mevcut kapsam dışında.

## I/O mimarisi — kabul edilen kararlar
- Sabit kanal önceliği yok: son geçerli komut geçerli.
- Modbus sahipliği kanal bazında kalıcı; program Modbus sahipli çıkışlara yazmaz. Modbus sahipli girişlerde program Modbus değerini okur.
- Modbus ve bulut izinleri aynı kanal için birbirini dışlar.
- BLE, RS232 ve bulut için tek ortak MANUAL biti; giriş ve çıkış kontrolü bu bit üzerinden yapılır.
- BLE ve RS232 tüm kanallara yerel manuel erişebilir; bulut yalnız izinli kanallara erişebilir.
- Modbus kendi kanallarına MANUAL gerektirmeden yazar; ortak biti değiştirmez.
- MANUAL ON mevcut değerleri korur; MANUAL OFF normal sahiplik düzenine döner.
- BLE bağlantı kopması, son geçerli manuel komutla sahipliği alan RS232/bulut kanalının 30 saniye iletişim timeout'u ve reset için manuel çıkış politikası uygulanır. Bulut heartbeat uygulandı; ayrıntılı timeout ve sahiplik testleri açık.
- Modbus için zorunlu watchdog yok; reset sonrası Modbus değerlerinin OFF başlaması öngörülüyor.

## Tamamlanan işler
- I/O Settings ekranı, modelden dinamik I/O sayısı, Modbus/bulut karşılıklı dışlama.
- NVS: modbusInputMask, modbusOutputMask, cloudInputMask, cloudOutputMask; 16 byte kayıt; kalıcılık testi PASS.
- BLE I/O ayarları: GET 0x78 / response 0x79; SET 0x7A / response 0x7B.
- PLC Manager ve DeviceApi manuel I/O ve sahiplik altyapısı; ortak C motoruna dokunulmaması hedefi.
- BLE: 0x36 ortak MANUAL, 0x37 SET INPUT, 0x39 SET OUTPUT; canlı I/O ekranı PASS.
- RS232: MANUAL ON/OFF, SET I1 1, SET Q1 1 (kanal ve değer örnekleri), GET INFO/STATE/IO.
- RS232 30 saniye timeout ve BLE–RS232 çapraz manuel kontrol testleri kullanıcı tarafından PASS olarak bildirildi.
- Windows seri terminal: modelden dinamik I/O butonları, RUN/STOP ve MANUAL göstergeleri, gerçek I/O maskelerine göre renkler; 1 saniye sorgulama, sıralı cevap bekleme, kısmi yazma düzeltmesi, gereksiz ekran yenilemelerinin önlenmesi. Kullanıcı testi PASS.
- Son commit kullanıcı tarafından onaylandı: `Add RS232 manual IO control and optimized live status monitoring` (hash bilinmiyor).

## TLS güvenlik aşaması — 6 Aralık 2026
- Ortak firebase_tls.cpp/.h eklendi; altı Firebase HTTPS modülünde setInsecure yerine CA doğrulaması kullanılıyor. src/CMakeLists.txt güncellendi.
- Google Trust Services R1–R4 ve GlobalSign Root CA güven deposu; NTP ile zaman hazırlığı, zaman hazır değilse bağlantı yapılmaz. Güvensiz bağlantıya fallback yok.
- ESP32dev pozitif test: token refresh, registry, monitor config, live/action publisher ve mevcut program sync kontrolü HTTP 200. BLE bağlıyken de canlı yayın başarılı. Yeni program senkronizasyonu kullanıcı tarafından doğrulandı.
- 134 saniyelik logda minimum boş heap 66120 B, son boş heap 99172 B; kararlı bölümde belirgin bellek sızıntısı görülmedi. Uzun süreli ve ESP32-S3 testleri henüz yapılmadı.
- Negatif test: geçici ISRG Root X1 CA ile Firebase refresh reddedildi (X509 -9984, HTTP -1); Wi-Fi ve PLC çalışmaya devam etti. Bu test refresh uç noktasında yapıldı.
- TLS commit kullanıcı tarafından onaylandı; sonraki Firebase HTTP 200 logları güvenli bağlantının çalıştığını gösterdi.
- Onaylanan commit: `Enforce TLS certificate verification for all Firebase connections`.
- Açık güvenlik notu: NTP zaman kaynağı kimlik doğrulamalı değil. BLE kopmasının kullanıcı kaynaklı olduğu ayrıca doğrulanmadı. Program yüklemede LittleFS uyarısı görüldü, ancak flash commit ve aktivasyon başarılı.

## Bulut manuel I/O — kapsam ve kabul kriterleri
1. Mevcut ESP32 Wi-Fi arayüzü, Firebase veri akışı, erişim kuralları ve Flutter bulut izleme sayfası incelendi. TLS doğrulama altyapısı uygulandı ve test edildi.
2. Mevcut bulut izlemeyi bozmadan ortak MANUAL durumunu ve izinli I/O kontrolünü ekle.
3. Yetkiyi cihaz ve sunucu tarafında doğrula; izin verilmeyen veya Modbus sahipli kanallara bulut yazmasını engelle. Eşleştirilmiş monitor yetkili kullanıcılar, cihazda Cloud izni verilen kanalları kontrol edebilir. Ayrı kullanıcı kontrol rolü eklenmeyecek (onaylandı).
4. Komut onayı, eski/tekrarlanan komutların engellenmesi, bağlantı kaybı ve 30 saniye timeout/heartbeat davranışını belirle ve test et. Yeniden bağlantıda eski komutlar uygulanmamalı.
5. Bulut, BLE, RS232 ortak MANUAL ve son geçerli komut testleri; izinli/izinsiz kanal, bağlantı kopması, reset ve fiziksel I/O geri dönüş testleri.
6. Commit ve bu dosyanın güncellenmesi.

## Sonraki aşamalar
- Modbus RTU Slave ve Windows Master TTL prototip testleri tamamlandı; BLE/NVS haberleşme ayarları tamamlandı; fiziksel RS485 testi açık.
- Windows Master uygulandı; LynraControl dinamik I/O ve genel amaçlı sorgu bölümleri ortak COM bağlantısını kullanıyor.

## Açık noktalar / doğrulama
- Bulut manuel kontrol uygulandı; Windows toplu kullanıcı testi başarılı. Ayrıntılı güvenlik ve Android doğrulaması açık.
- europe-west1 üzerinden mevcut cihaz kaydı ve program senkronizasyonu başarılı; yeni pairing testi bu aşamada yapılmadı.
- Modbus sahipliği TTL üzerinden doğrulandı; fiziksel RS485 hattı henüz test edilmedi.
- DeviceApi başarılı manuel I/O yazımında sahipliği ve timeout zamanını güncelliyor. Cloud heartbeat yalnız mevcut Wifi sahibi için yenileme yapmalı; sahipliği değiştirmemeli veya süresi dolmuş modu yeniden açmamalı. Bu kontrol DeviceApi::refreshCloudManual ile uygulandı; ayrı negatif testler açık.
- Bu belge sohbet kararları ve kullanıcı test bildirimlerine dayanır; güncel Git ağacı veya tüm firmware kaynakları bağımsız olarak yeniden denetlenmedi.

## Çalışma yöntemi
- Adım adım ilerle; her aşamada build ve cihaz testi, ardından commit.
- Değiştirilen kaynakları tam dosya olarak teslim et.
- Çalışan BLE/RS232, program motoru ve simülatörü gereksiz yere değiştirme.
- Her önemli aşama/karar ve commit sonrasında PROJECT_STATUS.md güncelle.
- Yeni sohbette bu belgeyi ve ilgili güncel kaynak dosyalarını yükle.

## RTDB SSE — Adım 2.1
- Ayrı SSE task, TLS doğrulaması, token kopyası; ilk taşıma aşamasında yalnız olay loglama yapıldı; sonraki aşamada komut yürütme eklendi.
- 2.1.1 bağlantı ve 2.1.2 RTDB değişiklik/silme PASS. 2.1.3 BLE eşzamanlı çalışma kullanıcı onayıyla PASS.
- 2.1.4 program transferi fonksiyonel PASS: SSE CLOSED, Wi-Fi OFF, transfer, yeniden bağlantı ve program sync doğrulandı. Wi-Fi un-init type=4 timeout açık; SSE başlamadan da oluştu. Disconnect + 250 ms denemesi çözmedi; geri alındığı güncel wifi_interface.cpp üzerinden doğrulandı.
- Minimum heap 39848 B görüldü; largest block düşüşü takip edilecek. Tek SSL EOF sonrası Action Publisher HTTP 200 ile toparladı.
- 2.1.5 SSID değiştirme ve geri dönüş kullanıcı onayıyla PASS; ani internet kesintisi ayrı test edilmedi.
- 2.1.6 token yenileme PASS: geçici 2 dakika aralıkla iki yenileme döngüsü, SSE kapanma ve yeni token ile yeniden bağlantı başarılı olarak değerlendirildi. Minimum heap 44064 B; kısa testte belirgin bellek sızıntısı görülmedi.
- Token yenileme aralığı 50 dakikaya geri getirildi; kullanıcı SSE commit onayı verdi.
- Adım 2.1 fonksiyonel testleri tamamlandı. Uzun süreli dayanıklılık, ani internet kesintisi ve ESP32-S3 doğrulaması açık.
- SSE commit kullanıcı tarafından onaylandı: `Implement secure Firebase RTDB streaming with automatic reconnection and token renewal`.

## Adım 2.2–2.3 — Cloud manuel kontrol
- DeviceApi::refreshCloudManual: yalnız mevcut Wifi sahibi, aktif ve süresi dolmamış MANUAL için heartbeat; sahiplik değişmez.
- RTDB commands: atomik kök PUT; MANUAL, SET_INPUT, SET_OUTPUT, HEARTBEAT. Benzersiz ID, zaman ve şema kontrolü, model kanal sınırı; ilk SSE snapshot uygulanmaz. RAM'de 64 ID replay cache; reset sonrası kalıcı değil.
- Dry-run geçerli komut, süre, indeks ve tip testleri PASS. Gerçek MANUAL ON ve fiziksel moda dönüş gözlendi.
- ACK: WiFi task üzerinden 8 elemanlı kuyruk, başarısız gönderimde tekrar deneme; commandAck alanları id/status/lastSeen, EXECUTED veya REJECT_API. Şema/zaman reddi ACK üretmez. Build ve rules publish kullanıcı onaylı.
- Live verisine inputCount, outputCount, cloudInputMask, cloudOutputMask eklendi. Okuma başarısızsa izin maskeleri sıfır. Build/rules kullanıcı onaylı.
- Flutter: ortak MANUAL, dinamik I/O, izinli butonlar, 10 saniye heartbeat, REST komut PUT (10 saniye geçerlilik), ACK ID eşleştirme. Komut otomatik tekrar gönderilmez.
- Windows native Firebase thread uyarısı ve Stream has already been listened to hatası sonrası live/action abonelikleri tekilleştirildi; ACK REST GET ile 500 ms aralıkla, en fazla 12 saniye beklenerek okunuyor.
- Windows toplu fonksiyon testi kullanıcı tarafından başarılı bildirildi. Ayrı ayrı test kayıtları bulunmadığından tüm negatif testlere PASS verilmedi. Native thread uyarısının tamamen kaybolduğu ayrıca doğrulanmadı.
- Bulut kontrol commit komutu verildi: `Implement secure cloud manual IO control with ACK and heartbeat`; commit sonucu bağımsız doğrulanmadı.

## Modbus RTU Slave ve Windows Master — 6 Aralık 2026
- UART1: ESP32 RX13/TX14, planlanan DE/RE GPIO23; S3 için DE/RE GPIO12. UART0 debug, UART2 mevcut RS232. S3 pinleri ve fiziksel RS485 henüz test edilmedi.
- Başlangıç ayarları: Slave ID 1, 9600 baud, 8N1. FT232 3.3 V TTL ile test edildi; transceiver mevcut değil.
- FC03 Device Info: 0x0000 model (8 register), 0x0008 serial (16), 0x0018 firmware (8), 0x0020 hardware (8), 0x0028 DI sayısı, 0x0029 DO sayısı. ASCII big endian. LC-44, UNASSIGNED, 0.1.0, PROTO, 4/4 doğrulandı.
- FC03/06/16 holding: I1–I32 0x0100–0x011F, Q1–Q32 0x0200–0x021F; değerler 0/1. FC01/05/15 coil çıkışları, FC02 discrete girişleri, sıfır tabanlı adresler. FC04 I/O okuma desteği bildirildi ancak ayrı test açık.
- Yalnız mevcut ve Modbus sahipli kanallar yazılabilir; FC15/16 bütün kanalları değişiklik öncesi doğrular. FC01/02/03/05/06/15/16, yetkisiz kanal ve atomik çoklu yazma testleri kullanıcı onayıyla PASS. BLE ve buluttan değerler doğrulandı.
- Windows Master: aynı sayfada LynraControl dinamik I/O butonları ve genel amaçlı Modbus; ortak sıralı COM motoru, periyodik okuma, DEC/HEX/ASCII ve TX/RX logları. Yeni pubspec bağımlılığı yok. Genel amaçlı tüm FC seçeneklerinin ayrı testi açık.
- İlk testte iki farklı Master ile yaklaşık %50 timeout görüldü. UART_MODE_RS485_HALF_DUPLEX yerine UART_MODE_UART seçildi; başlangıçta düzensiz hatalar sürdü. Diagnostic loglarında alınan frame CRC ve UART gönderim sonuçları başarılıydı; hataların kesin kök nedeni belirlenmedi.
- Kendi Windows Master ile 100 ms periyodik okuma sırasında I/O değiştirme sıfır timeout; diagnostic logları kaldırılıp UART_MODE_UART korunarak aynı test tekrarlandı, kullanıcı sorun olmadığını bildirdi. TTL fonksiyonel PASS. Wi-Fi/Firebase/SSE aktifken de haberleşme gözlendi.
- Commit komutu verildi: `Implement Modbus RTU slave and Windows master with live IO control`; commit/push sonucu ve hash henüz doğrulanmadı.

## Modbus haberleşme ayarları — 6 Aralık 2026
- BLE GET 0x7C / response 0x7D; SET 0x7E / response 0x7F.
- Slave ID 1–247; baud 9600/19200/38400/57600/115200; parity None/Even/Odd; stop bit 1/2. Varsayılan 1, 9600, 8N1.
- Firmware: modbus_slave.cpp/.h ve ble_interface.cpp güncellendi. NVS modbus_cfg 7 byte; değişmeyen ayarlar tekrar yazılmaz. MANUAL veya program transferi sırasında değişiklik reddedilecek şekilde tasarlandı; negatif test açık.
- Flutter: lynra_ble_service.dart, device_settings_page.dart ve yeni modbus_settings_page.dart. Cihaz Ayarları üzerinden Türkçe/İngilizce Modbus ayarları; kaydetme sonrası geri okuma.
- Derlemede misleading-indentation hatası düzeltildi. Varsayılan haberleşme testi kullanıcı tarafından yapıldı.
- Slave ID 7, 19200 baud, Even parity, 1 stop bit ile reset gerektirmeden haberleşme ve reset sonrası kalıcılık kullanıcı onayıyla PASS. Diğer kombinasyonlar ayrı ayrı test edilmedi.
- Commit komutu verildi: `Add persistent Modbus RTU settings with BLE configuration`; commit/push sonucu ve hash doğrulanmadı.

## Önceki aşamalardan kalan doğrulamalar
1. Modbus ayarları fonksiyonel PASS; kalan doğrulamalara geçmeden önce commit/push durumunu kontrol et.
2. FC04, program çalışırken Modbus giriş/çıkış sahipliği, reset sonrası OFF ve çapraz yerel yazma testleri açık.
3. Gerçek RS485 transceiver ile DE/RE yön kontrolü, uzun süreli haberleşme ve ESP32-S3 doğrulaması PCB aşamasında yapılacak. TTL testi fiziksel RS485 onayı değildir.
4. Cloud komut TTL 10000 ms değişikliği sonrası build/commit doğrulaması, Android toplu test, replay/heartbeat timeout/çapraz sahiplik/bağlantı kaybı/reset negatif testleri açık.
5. Her önemli aşama ve commit sonrasında PROJECT_STATUS.md güncelle.

## Üretim kimliği ve OTA mimarisi — 7 Aralık 2026
- Ticari model, PCB ID, PCB revizyonu ve Hardware Profile ID bağımsız alanlar. I/O sayıları model adından değil capability alanlarından okunur. Referans profil 1 ESP32 prototip, profil 2 ESP32-S3 prototip. Factory App yayınında sabit profil–MCU eşleştirme kısıtı eklenmeyecek.
- İmzalı üretim kaydı: MAC bağlı ECDSA P-256, unique code, TLV kimlik ve capability alanları, NVS kalıcılığı. Aktif kayıt değiştirilmez; geçerli desteklenen kimlik yoksa fiziksel I/O devre dışı. Eski prototip formatına geriye dönük uyumluluk yok.
- Capability sırası DI, DO, AI, AO, RS232, RS485, BLE, WiFi, RTC; prototip [4,4,0,0,1,1,1,1,0]. WiFi capability lisans değildir.
- BLE üretim aktarımı 0x74/0x80/0x82/0x84; kimlik 0x76/0x77 TLV. Modbus ve RS232 kimlik alanları genişletildi; yeni haritanın ayrı cihaz testi açık. Factory App üretim aktivasyonu, Firebase ACTIVE kaydı ve LittleFS ilk üretim hazırlığı gerçek ESP32 üzerinde PASS.
- OTA manifest 170 byte: size LE32, versionCode LE32, target byte, profil sayısı byte, 16 LE32 profil ID, SHA256 32 byte, ECDSA imza 64 byte. Uyumluluk MCU target + profil üyeliği; model ve PCB revizyonu kriter değil. Firmware katalog anahtarı SHA256(JSON.stringify([target,version])); Storage firmware/profile/<target>/<version>/firmware.bin. Katalog schemaVersion 2.
- 6.3.2A Factory App imzalama/yayınlama PASS. 6.3.2B Firebase pairing ve OTA link fonksiyonları deploy PASS; üretim kaydı yetkili kimlik kaynağı. Link süresi 24 saat, pairing doğrulaması ve sürüm kontrolü korunuyor.
- 7.1 Flutter Windows build, BLE model/4DI/4DO ve hesap eşleştirme PASS. Firestore model LC-4DI-4DO, PCB PROTO, rev 1.0, profil 1, target ESP32, capabilities ve monitor false doğrulandı. Cihaz ayarları ekranında tüm kimlik alanlarının gösterimi doğrulanmadı; OTA ekranında gösterim doğrulandı.
- 7.2 Flutter OTA build ve gerçek BLE OTA 0.1.0 → 0.1.1 PASS; BLE ve Firestore yeni sürüm doğrulandı. Boot app1, state VALID, rollback enabled, üretim kimliği ACTIVE. İmza/SHA256 negatif testleri yapılmadı.
- LittleFS program kalıcılığı enerji kesintisi sonrası PASS; bir kural, RUN, program ID 5c0a953a2b35412000ada35f1a3a50b5bdf3a5b5d102cbe32d9b1404d920e5a7.
- 7.3 Web OTA index.html yeni TLV/manifest/katalog yapısına uyarlandı ve yayınlandı. Link oluşturma/doğrulama, Web BLE kimlik kontrolü, gerçek OTA 0.1.1 → 0.1.2, BLE ve Firestore sürümü PASS. Aynı program ID ve RUN geri yükleme doğrulandı. Son OTA sonrası ACTIVE logu ayrıca paylaşılmadı.
- 7.4.1 ESP32 hedefli profil 2 firmware 0.1.3 yayınlandı; profil 1 cihazına güncelleme sunulmadı: uygulama filtresi PASS. Bu test yayını geçerli üretim firmware'i olarak kullanılmamalı. Factory App kısıtlanmayacak.
- Üretim kimliği revizyonu fonksiyonel olarak tamamlandı; negatif güvenlik testleri kullanıcı kararıyla ertelendi. Git commit/push sonuçları (website yayını dışında) henüz doğrulanmadı.

## Güncel sonraki adım
- ESP firmware, Factory App, normal Flutter uygulaması/Firebase ve website repo commit/push durumlarını kontrol et. Yeni üretim kimliği revizyonunu kaydet.
- PCB tasarımına dön: ESP32-S3-WROOM-1-N16R8 referans modül. Fiziksel RS485 ve S3 gerçek donanım doğrulaması açık.
- Ertelenen OTA testleri: ESP seviyesinde yanlış profil/target, geçersiz imza, bozuk imaj, downgrade; Firebase negatif link kontrolleri ve Android doğrulaması. Bunlara PASS verilmedi.
- Yeni üretim kimliğiyle WiFi lisanslı registry ve bulut izleme akışını yeniden doğrula; registerDevice uyarlaması ayrıca kontrol edilmeli. Önceki bulut ve Modbus açık testleri geçerlidir.
