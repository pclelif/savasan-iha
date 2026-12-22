# SAS AEROSPACE — Unreal Engine Simülasyon Teslim Paketi

**Proje:** `SavasanIHA_SimEngine` (Talon 1400 · UE 5.7.1 · JSBSim 200 Hz 6-DoF · ROS 2 / IMX477)  
**Hazırlayan:** Elif Poçulu (Simülasyon Birimi)  
**Referans:** `01_Unreal_Engine_Simulasyon.md` Görev Belgesi & TEKNOFEST 2026 KTR §4.1 / §4.2 / §5 / §8.3

Bu klasör, görev belgesinde istenen **tüm raporları, KTR grafiklerini, zaman damgalı logları, AI ekibi ham 4K görüntü/etiketlerini ve 6-DoF taktik test videolarını** tek yerde düzenli olarak toplar.

---

## Klasör ve Dosya Haritası

### `01_Raporlar_ve_Dokumantasyon/` — Mimari, Doğrulama ve Ekip Rehberleri
| Dosya | Ne İşe Yarar / Görev Belgesi Karşılığı |
|---|---|
| `01_Mimari_ve_ArduPilot_Yol_Karsilastirmasi.md` | Sistem mimari diyagramı, port haritası, **Unreal ↔ ArduPilot 2 teknik yol karşılaştırması** ve **bilinen sınırlar / ilk hata listesi** (§2, §4, §6) |
| `02_Tekrarlanabilirlik_Log_Karsilastirma_Raporu.md` | Aynı başlangıç koşulu & `seed=42` ile yapılan **Koşu 1 vs Koşu 2** log karşılaştırması (`0.000 m` fark, birebir determinizm kanıtı — §3D, §6) |
| `03_Talon1400_Veri_Dogrulama_Listesi.md` | Hangi uçak/motor/kamera parametrelerinin kesinleştiği, hangilerinin `[ASSUMPTION]` olduğu (§3A, §6) |
| `04_Embedded_Ekibi_Arayuz_ve_Koordinat_Rehberi.md` | Embedded ekibi için NED/ENU koordinat sistemi, `UDP 5505/5506`, `RTP 5600`, ROS 2 topic'leri ve frekanslar (§3A, §5) |
| `05_Kamera_IMX477_Kalibrasyon_Ozeti.md` | Sony IMX477 (`4056×3040`, `-10°` montaj, `118°` etkin HFOV, `<%16` distorsiyon) optik modeli (§3B) |
| `05_IMX477_Kalibrasyon.yaml` | ROS 2 / OpenCV uyumlu IMX477 kamera kalibrasyon dosyası (`camera_info`) |
| `06_AI_Ekibi_Veri_ve_Entegrasyon_Rehberi.md` | AI ekibi için ham yayın (`TCP 5510` / `RTP 5600`), canlı harici model portları (`UDP 5512` / `5514`), **4/9/12 parça tarama (SAHI)** JSON şeması ve veri bölme kuralları (§5, §7) |
| `07_Kurulum_ve_Calistirma_README.md` | Başka ekip bilgisayarında (Windows / macOS / Ubuntu ROS 2) sıfırdan kurulum ve çalıştırma rehberi (§4, §6) |

---

### `02_KTR_Grafikleri/` — Rapor ve Sunuma Hazır Mühendislik Grafikleri (§3D & KTR §8.3)
| Dosya | İçerik |
|---|---|
| `01_Itki_4S_Motor_Pervane_Dogrulama.png` | 4S motor + APC 13×6.5 pervane RPM / itki / güç doğrulama grafiği |
| `02_Catapult_Kalkis_Seyir_ve_Yan_Ruzgar.png` | Catapult (elden atış) kalkış, `55–65 km/h` seyir hızı, durgun hava vs `4 m/s` yan rüzgâr karşılaştırması |
| `03_G_Force_Manevra_Tepkisi.png` | Manevra sırasında `Nz` G-Force yükü, hücum açısı (`AoA`) ve kontrol yüzeyi tepkisi (§7) |
| `04_Kilitlenme_Otonom_Cift_Rakip_KTR_8_3.png` | Çift rakip (Kırmızı → Mavi) 6-DoF otonom kilitlenme: 2B yörünge, `ex/ey` merkezleme hatası, kilit süresi, IoU & kapsama (`1000 pts`, `0` ceza) |
| `05_Kamikaze_QR_Dalis_ve_Pas_Gecme_KTR_8_3.png` | Kamikaze `≥100 m` dalış profili, 45° duvar görüş hattı, ham piksel QR okuma başarısı ve G-sınırlı pas geçme |
| `06_HSS_Dinamik_Kacinma_KTR_8_3.png` | 3 dinamik HSS bölgesinden `2 m/s` yan rüzgârda `0.0 s` ihlal ile yerel kaçınma raporu |
| `07_Failsafe_Link_Kopma_RTL_KTR_8_3.png` | Kontrol/telemetri bağlantısı kopmasında otomatik `RTL` (eve dönüş) testi |
| `08_Failsafe_RC_Kopma_Terminate_KTR_8_3.png` | RC kumanda kaybında `Flight Terminate` (uçuş sonlandırma) testi |
| `09_Failsafe_Geofence_Sinir_Korumasi_KTR_8_3.png` | Yarışma sahası sınır (Geofence) ihlali geri dönüş testi |
| `10_Failsafe_Watchdog_ve_Hatali_Tespit_KTR_8_3.png` | Hatalı tespit reddi ve simülasyon durması (Watchdog) güvenlik testi |
| `11_Tekrarlanabilirlik_Kosu1_vs_Kosu2_Fark_Grafigi.png` | Koşu 1 vs Koşu 2 yörünge, irtifa, kilit süresi ve `0.000 m` mutlak fark grafiği |
| `12_Hedef_Takip_Mesafe_Boyut_Raporu.png` | IMX477 kamera açısı, 3B mesafe ve hedef piksel boyutu (`%`) takip raporu |

---

### `03_Telemetri_ve_Test_Loglari/` — Zaman Damgalı Ham CSV & Özet JSON Logları (§3D)
- **`01_Ucus_Fizigi/`**: `catapult_cruise_calm.csv`, `catapult_cruise_crosswind4mps.csv`, `gforce_maneuver.csv`, `flight_test_summary.json`
- **`02_Kilitlenme_Gorevi/`**: `kilitlenme_mission_log.csv`, `kilitlenme_mission_summary.json`, `tekrarlanabilirlik_kosu_1.csv`, `tekrarlanabilirlik_kosu_2.csv`
- **`03_Kamikaze_QR_Gorevi/`**: `kamikaze_telemetry.csv`, `kamikaze_summary.json`
- **`04_HSS_ve_Failsafe/`**: Dinamik HSS, Link→RTL, RC→Terminate, Geofence ve Watchdog CSV + JSON özetleri
- **`05_Hedef_Takip/`**: `hedef_takip_samples.csv`

---

### `04_AI_Ham_Goruntuler_ve_Etiketler/` — AI Ekibi Örnek Ham 4K Kareler & Etiketler (§5)
| Dosya | Açıklama |
|---|---|
| `01_Kilitlenme_Ham_IMX477_4K.png` + `_YOLO.txt` | Unreal `L_LockOnTest` ham `4056×3040` IMX477 karesi ve eşleşen YOLO bounding-box etiketi |
| `02_HedefTakip_Ham_IMX477_4K.png` + `_Metadata.json` | Unreal `L_TargetTrackingTest` ham `4056×3040` karesi ve tam 3B/2B yer gerçeği metaverisi |
| `03_Kamikaze_Canli_Okunan_QR_Karesi.jpg` | `L_KamikazeTest` dalışı sırasında canlı ham piksellerden QR çözümlenen gerçek kare |
| `04_Kamikaze_Referans_QR_Hedefi.png` | `2 m × 2 m` ISO 18004 yer QR hedef dokusu (`milliTeknoloji`) |

---

### `05_Test_Videolari/` — HD 6-DoF Görev Tekrar Videoları (`1280×720 H.264 MP4`)
| Dosya | Açıklama |
|---|---|
| `01_Kilitlenme_Cift_Rakip_6DoF_Taktik_Replay.mp4` | Çift rakip 6-DoF kilitlenme görev tekrarı (2B arena + IMX477 `AV` vuruş alanı, `3×3` tarama, `#FF0000` kilit & hakem durumu) |
| `02_Kamikaze_QR_Dalis_6DoF_Taktik_Replay.mp4` | Kamikaze `≥100 m` dalış profili, 45° kalkan duvarı, QR okuma & G-sınırlı pas geçme tekrarı |
| `03_HSS_Dinamik_Kacinma_6DoF_Taktik_Replay.mp4` | 3 dinamik HSS bölgesinden kaçınma YKİ taktik radar tekrarı (`0.0 s` ihlal, `0` ceza) |

> **Not:** Bu 3 video, gerçek 200 Hz JSBSim 6-DoF telemetri loglarından doğrudan üretilmiş **taktik/telemetri tekrar videolarıdır**. Unreal Editor içindeki 3B sahnelerden yeni sadeleştirilmiş Broadcast OSD ile alacağın canlı ekran kayıtlarını da doğrudan bu `05_Test_Videolari/` klasörüne ekleyebilirsin.

---

## Diğer Ekiplerle Kalan Son Entegrasyon Adımları (Etap 4–5)
- **Embedded Ekibi:** Ubuntu VM üzerinde `ros2_unreal_bridge_node.py` + ArduPlane SITL / MAVROS canlı kapalı döngü doğrulaması.
- **AI Ekibi:** Eğitilen gerçek nesne/QR tespit modelinin `UDP 5512` (Kilitlenme) ve `UDP 5514` (Kamikaze) üzerinden bağlanıp karşılaştırmalı grafiklerinin alınması.
- **Saha Doğrulaması:** Uçak aerodinamik `[ASSUMPTION]` parametrelerinin ve fiziksel IMX477 QR okuma mesafesinin gerçek uçuş/yer testleriyle kalibre edilmesi.
