# Simülasyon Dokümanları

Talon 1400 (UE 5.7 + JSBSim 200 Hz 6-DoF + IMX477) simülasyon ortamının raporları, test grafikleri, logları ve örnek verileri.

**Kod deposu:** https://github.com/pclelif/savasan-iha

## Klasör Yapısı

- `01_Raporlar_ve_Dokumantasyon/` — Mimari ve ArduPilot bağlantı karşılaştırması, tekrarlanabilirlik raporu, Talon 1400 veri doğrulama listesi, Embedded/AI arayüz rehberleri, IMX477 kalibrasyon dosyaları ve kurulum adımları.
- `02_KTR_Grafikleri/` — İtki, catapult kalkış, G-force, kilitlenme, kamikaze QR, HSS/failsafe, tekrarlanabilirlik ve hedef takip grafikleri (300 DPI).
- `03_Telemetri_ve_Test_Loglari/` — Test koşularının ham CSV logları ve JSON özetleri.
- `04_AI_Ham_Goruntuler_ve_Etiketler/` — Örnek 4K ham IMX477 kareleri, YOLO etiketleri (`classes.txt`: `0: aircraft`, `1: qr_target`) ve hedef takip metaverisi.
- `05_Test_Videolari/` — 6-DoF telemetri loglarından üretilmiş 2B taktik tekrar videoları (MP4).

## Kısa Notlar

- `04_Kilitlenme` grafiği ve logları güdüm/hakem doğrulaması için `headless` + `oracle_baseline` modunda alınmıştır (canlı kamera algılama sonucu değildir).
- `05_Kamikaze` koşusu `headless` sentetik IMX477 piksel QR çözümüdür; gerçek kamera okuma mesafesi saha testiyle doğrulanmalıdır.
- Aerodinamik/atalet parametrelerindeki varsayımlar `[ASSUMPTION]` etiketiyle `01_Raporlar_ve_Dokumantasyon/03_Talon1400_Veri_Dogrulama_Listesi.md` içinde listelenmiştir.
