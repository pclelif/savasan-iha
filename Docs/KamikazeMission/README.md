# Kamikaze İHA Görevi — QR Kod Dalış & Pas Geçme Simülasyonu (`L_KamikazeTest`)

`/Game/Talon1400/L_KamikazeTest`, **TEKNOFEST 2026 Savaşan İHA Şartnamesi §6.2**, **Tablo 4 (§7.2.2)** ve **SAS Aerospace KTR 2026 §4.2 / §8.3.4** isterlerine göre tasarlanmış adanmış **6-DoF otonom Kamikaze (QR yer hedefi dalış ve güvenli pas geçme)** görev sahnesidir.

- Mevcut tüm haritalar (`L_TalonTest`, `L_CameraTest`, `L_FlightTest`, `L_TargetTrackingTest`, `L_LockOnTest`, `L_FailsafeTest`) ve `BP_Talon1400`, `BP_IMX477CameraRig`, `RT_IMX477_Stream` varlıkları **dokunulmadan korunmuştur**.
- IMX477 sabit burun kamerası montajı (**`-10°` pitch, `(42.826, 0, 0) cm`**) birebir korunmuştur; yalnızca `L_KamikazeTest` içinde akıcı ve keskin ham QR akışı için `RT_IMX477_Kamikaze` (`1600×1200 @ 10 FPS`, `JpegQuality = 85`, isteğe bağlı `CaptureScene`) kullanılır.

---

## 1. Kapsam ve Doğruluk Sınırları (Anti-Faking Beyanı)

- **Uçuş Fiziği (`JSBSim 6-DoF`):** `Sim/kamikaze_mission_runner.py`, `Sim/JSBSim/aircraft/talon1400/talon1400.xml` modeliyle `200 Hz` sabit adımda çalışır. Aerodinamik/atalet türevleri gerçek uçuş testiyle doğrulanana kadar `[ASSUMPTION]` etiketlidir; sonuçlar sertifikalı gerçek uçuş performansı olarak sunulmamalıdır.
- **QR Okuma Mesafesi Sınırı (Görev Belgesi §7):** Simülasyondaki QR okuma mesafesi gerçek fiziksel IMX477 lensinin MTF, odak, hareket bulanıklığı (motion blur) veya güneş parlaması performansını tek başına kanıtlamaz.
- **Algılayıcı / Hakem Ayrımı:** `Sim/qr_codec.py` içindeki gerçek piksel ISO/IEC 18004 Reed-Solomon çözücü (veya yüklüyse OpenCV `QRCodeDetector.detectAndDecode()`) **yalnızca ham kamera pikselleriyle** çalışır; yer gerçeği (`ground_truth_oracle`) QR köşe izdüşümleri ve 45° duvar görüş hattı kontrolü yalnızca bağımsız hakem (`Sim/kamikaze_judge.py`) denetimi için kullanılır.
- **Dahili PIE Önizlemesi (`KINEMATIC PREVIEW`):** JSBSim süreci başlatılamazsa devreye giren görsel önizleme HUD üzerinde açıkça `KINEMATIC PREVIEW` olarak etiketlenir ve uçuş fiziği kanıtı değildir.

---

## 2. Modellenen Şartname §6.2 & KTR §4.2 Kuralları

| Kural / Algoritma | Kaynak | Uygulama Detayı |
|---|---|---|
| **Yer QR Hedefi & 45° Plakalar** | Şartname §6.2, Şekil 3 | `(N=280 m, E=0 m)` pist ekseninde `2.0 m × 2.0 m` ISO 18004 QR (`T_KamikazeQR`), dört yanında `45°` dışa eğimli `3.0 m` yüksekliğinde kalkan duvarlar (`W` tuşuyla açık pist ↔ 45° duvarlı mod geçişi) |
| **Minimum Dalış Başlangıç İrtifası** | Şartname §6.2 | Kalkış pistine göreli `≥ 100.0 m AGL` zorunluluğu (altında başlayan dalış hakem tarafından reddedilir) |
| **Hedef Vuruş Alanı (`AV`) — Sıfır Tolerans** | Şartname §6.2, Şekil 4 | `u ∈ [0.25, 0.75]`, `v ∈ [0.10, 0.90]`. `kamikazeBitisZamani ± 1.0 s` (2 sn pencere) içinde en az 1 karede **QR'ın 4 köşesinin tamamı** `AV` içinde ve 45° duvarlarca kapatılmamış olmalı + en az 1 karede QR metni doğru çözümlenmeli |
| **Dalış Profili & Hız Bandı** | KTR §4.2.2 | `30°–45°` kontrollü dalış, rölanti gaz ile operasyonel dalış hızı `25–30 m/s` bandında |
| **Görüntü Düzlemi PID (`ex, ey`)** | KTR §4.2.3 | `e_x = (u - u_0)/(W/2)`, `e_y = (v - v_0)/(H/2)` + rüzgâr telafili yer izi (ground-track) güdümü |
| **Kademeli Pas Geçme & G-Yükü** | KTR §4.2.4, §8.3.4 | `n = 1 + v²/(r·g) ≈ 1.93 g` hedefleyen hız-ölçekli ve `Nz` sınırlı kademeli `PULL_UP` (`max Nz < 2.80 g`, `min Alt ≥ 20 m` emniyet tabanı) |
| **Çoklu Kare QR Doğrulama & Paket** | KTR §4.2.5, Tablo 4 | Ardışık karelerde eşleşen okuma + checksum → `/api/kamikaze_bilgisi` (`kamikazeBaslangicZamani`, `kamikazeBitisZamani`, `qrMetni`, `≤ 2.0 s` teslim süresi). Geçerli: `+300` puan (tur başına en fazla 1); hatalı paket: `-30` puan |

---

## 3. Ağ Portları (`L_KamikazeTest`)

| Port | Protokol | Yön | İçerik |
|---|---|---|---|
| `5505` | UDP | Python JSBSim → UE5 (`ATalonFlightBridgeActor`) | Ownship Talon 1400 6-DoF konum, yönelim, hız, kontrol yüzeyleri, RPM |
| `5510` | TCP | UE5 (`ATalonCameraStreamActor`) → QR Algılayıcı / AI | **Ham** IMX477 `1600×1200` (`10 FPS`, `Q=85`) JPEG akışı (sıfır HUD/overlay kirliliği) |
| `5513` | UDP | Python Kamikaze Runner → UE5 (`ATalonKamikazeMissionManager`) | FSM durumu, QR tespit kutusu/metni, okuma sayısı, `Nz`, hakem ve opsiyonel HSS bölgeleri |
| `5514` | UDP | Harici AI / QR Düğümü → Kamikaze Runner (`--detector external`) | AI ekibinin kendi OpenCV / YOLO + QR okuyucu çıktılarını bağlama portu |

---

## 4. Senaryolar ve Çalıştırma

### Unreal Editor (`L_KamikazeTest`)
1. `/Game/Talon1400/L_KamikazeTest` haritasını açıp **Play (PIE)** basın. JSBSim 6-DoF otomatik başlar (`JSBSIM 6-DoF` rozetini görün).
2. Kısayollar:
   - **`C`**: 4 taktik kamera çevrimi (`IMX477 Nose` → `Ownship Chase` → `Dive Side Tactical` → `Target Ground Cam`)
   - **`1`–`5`**: Senaryo seçimi:
     1. `Standard Dive (45° Walls)` — 2026 Şartname §6.2 standart 45° duvarlı dalış
     2. `Open Runway QR` — Açık pist QR geçişi (duvarlar gizli)
     3. `Crosswind 4 m/s` — `4 m/s` yan rüzgârda rüzgâr telafili dalış
     4. `HSS + Kamikaze` — Yaklaşma ve tırmanışta aktif HSS kaçınmalı Kamikaze (`0.00 s` HSS ihlali)
     5. `Low-Alt Abort Safety` — Okunamayan QR durumunda otomatik güvenli pas geçme testi
   - **`W`**: 45° `3 m` kalkan duvarlarını aç/kapat
   - **`T`**: `AV` vuruş alanı + QR tespit kutusu + durum bandı + sunucu saati aç/kapat
   - **`G`**: Yer gerçeği (GT) QR köşe parantezlerini aç/kapat
   - **`F`**: Harici kameralarda 3B uçuş izini aç/kapat (IMX477 burun kamerasını kirletmez)
   - **`H`**: HUD panellerini aç/kapat | **`R`**: Görevi sıfırla

### Terminal (Canlı UE5, Harici AI veya Headless Doğrulama + KTR §8.3.4 Grafik)
```zsh
# Canlı UE5 — Standart 45° duvarlı 6-DoF Kamikaze dalışı
./Sim/run_kamikaze_mission.sh

# Açık pist / 4 m/s yan rüzgâr / HSS kaçınmalı Kamikaze
./Sim/run_kamikaze_mission.sh --scenario kamikaze_open_runway
./Sim/run_kamikaze_mission.sh --scenario kamikaze_crosswind --wind-mps 4.0
./Sim/run_kamikaze_mission.sh --scenario kamikaze_hss_approach

# AI ekibi harici QR dedektörü (TCP 5510'dan ham kare okuyup UDP 5514'e JSON gönderir)
./Sim/run_kamikaze_mission.sh --detector external --external-det-port 5514

# Tam 8/8 otomatik doğrulama paketi ve KTR §8.3.4 6 panelli rapor grafiği
Sim/.venv/bin/python Sim/test_kamikaze_mission.py
Sim/.venv/bin/python Sim/tools/analyze_kamikaze_log.py --latest
```

### Harici AI / QR Dedektörü JSON Formatı (`UDP 5514`)
```json
{
  "detector_source": "jetson_opencv_qr",
  "detected": true,
  "decoded": true,
  "qr_text": "milliTeknoloji",
  "confidence": 0.97,
  "latency_ms": 11.2,
  "bbox_uv": [0.46, 0.44, 0.54, 0.52],
  "corners_uv": [[0.46, 0.44], [0.54, 0.44], [0.54, 0.52], [0.46, 0.52]]
}
```
