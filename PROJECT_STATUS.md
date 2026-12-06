# LynraControl — PROJECT STATUS

Son güncelleme: 6 Aralık 2026

## Ürün kapsamı
- Dijital I/O akıllı röle; ladder ve analog I/O mevcut kapsam dışında.
- ESP32-S3-WROOM-1-N16R8 referans PCB modülü; LC-44 prototipi 4DI/4DO.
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
- BLE bağlantı kopması, son geçerli manuel komutla sahipliği alan RS232/bulut kanalının 30 saniye iletişim timeout'u ve reset için manuel çıkış politikası uygulanır. Bulut heartbeat ayrıntıları henüz doğrulanmadı.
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

## Sıradaki iş — bulut manuel I/O (Modbus'tan önce)
1. Mevcut ESP32 Wi-Fi arayüzü, Firebase veri akışı, erişim kuralları ve Flutter bulut izleme sayfası incelendi. TLS doğrulama altyapısı uygulandı ve test edildi.
2. Mevcut bulut izlemeyi bozmadan ortak MANUAL durumunu ve izinli I/O kontrolünü ekle.
3. Yetkiyi cihaz ve sunucu tarafında doğrula; izin verilmeyen veya Modbus sahipli kanallara bulut yazmasını engelle. Eşleştirilmiş monitor yetkili kullanıcılar, cihazda Cloud izni verilen kanalları kontrol edebilir. Ayrı kullanıcı kontrol rolü eklenmeyecek (onaylandı).
4. Komut onayı, eski/tekrarlanan komutların engellenmesi, bağlantı kaybı ve 30 saniye timeout/heartbeat davranışını belirle ve test et. Yeniden bağlantıda eski komutlar uygulanmamalı.
5. Bulut, BLE, RS232 ortak MANUAL ve son geçerli komut testleri; izinli/izinsiz kanal, bağlantı kopması, reset ve fiziksel I/O geri dönüş testleri.
6. Commit ve bu dosyanın güncellenmesi.

## Sonraki aşamalar
- Modbus RTU Slave: kanal sahipliği, register haritası ve FC desteği; gerçek haberleşme testleri henüz yapılmadı.
- Windows genel amaçlı Modbus RTU Master: FC01/02/03/04/05/06/15/16, COM ayarları, hex ve periyodik okuma.

## Açık noktalar / doğrulama
- Bulut manuel kontrol henüz uygulanmadı. RTDB SSE seçildi; taşıma testleri aşağıda. Komut/ACK şeması ve izin maskelerinin canlı veride yayınlanması bekliyor.
- europe-west1 üzerinden mevcut cihaz kaydı ve program senkronizasyonu başarılı; yeni pairing testi bu aşamada yapılmadı.
- Modbus sahiplik altyapısının gerçek Modbus hattında çalışması henüz doğrulanmadı.
- DeviceApi başarılı manuel I/O yazımında sahipliği ve timeout zamanını güncelliyor. Cloud heartbeat yalnız mevcut Wifi sahibi için yenileme yapmalı; sahipliği değiştirmemeli veya süresi dolmuş modu yeniden açmamalı. Ayrıntılar uygulanacak ve test edilecek.
- Bu belge sohbet kararları ve kullanıcı test bildirimlerine dayanır; güncel Git ağacı veya tüm firmware kaynakları bağımsız olarak yeniden denetlenmedi.

## Çalışma yöntemi
- Adım adım ilerle; her aşamada build ve cihaz testi, ardından commit.
- Değiştirilen kaynakları tam dosya olarak teslim et.
- Çalışan BLE/RS232, program motoru ve simülatörü gereksiz yere değiştirme.
- Her önemli aşama/karar ve commit sonrasında PROJECT_STATUS.md güncelle.
- Yeni sohbette bu belgeyi ve ilgili güncel kaynak dosyalarını yükle.

## RTDB SSE — Adım 2.1
- Ayrı SSE task, TLS doğrulaması, token kopyası; henüz yalnız olay loglama, I/O komutu uygulanmıyor.
- 2.1.1 bağlantı ve 2.1.2 RTDB değişiklik/silme PASS. 2.1.3 BLE eşzamanlı çalışma kullanıcı onayıyla PASS.
- 2.1.4 program transferi fonksiyonel PASS: SSE CLOSED, Wi-Fi OFF, transfer, yeniden bağlantı ve program sync doğrulandı. Wi-Fi un-init type=4 timeout açık; SSE başlamadan da oluştu. Disconnect + 250 ms denemesi çözmedi; geri alındığı güncel wifi_interface.cpp üzerinden doğrulandı.
- Minimum heap 39848 B görüldü; largest block düşüşü takip edilecek. Tek SSL EOF sonrası Action Publisher HTTP 200 ile toparladı.
- 2.1.5 SSID değiştirme ve geri dönüş kullanıcı onayıyla PASS; ani internet kesintisi ayrı test edilmedi.
- 2.1.6 token yenileme PASS: geçici 2 dakika aralıkla iki yenileme döngüsü, SSE kapanma ve yeni token ile yeniden bağlantı başarılı olarak değerlendirildi. Minimum heap 44064 B; kısa testte belirgin bellek sızıntısı görülmedi.
- Token yenileme aralığı kaynakta tekrar 50 dakikaya getirildi; son sürümün build ve cihaz testi bekliyor.
- Adım 2.1 fonksiyonel testleri tamamlandı. Uzun süreli dayanıklılık, ani internet kesintisi ve ESP32-S3 doğrulaması açık.
- SSE aşaması henüz commit edilmedi; komut/ACK, replay koruması ve heartbeat bekliyor.

## Bir sonraki adım
- 50 dakika sürümünü derle ve cihazda başlangıç bağlantısını doğrula; ardından SSE altyapısını commit et.
- Adım 2.2: güvenli komut/ACK şeması, süre ve tekrar kontrolü, RTDB erişim kuralları; ardından DeviceApi üzerinden izinli manuel I/O ve heartbeat.
