# SAS AEROSPACE — Simülasyon Mimarisi, ArduPilot Bağlantı Karşılaştırması ve Bilinen Sınırlar

**Proje:** `SavasanIHA_SimEngine` (Talon 1400 — TEKNOFEST 2026 Savaşan İHA)  
**Hazırlayan:** Simülasyon Birimi  
**Kapsam:** Görev Belgesi §2, §4, §5, §6 ve KTR §8.3

---

## 1. Sistem Mimarisi Diyagramı

Unreal Engine 5.7 yalnızca **3B görselleştirme, dünya geometrisi ve IMX477 kamera sensör katmanı** olarak çalışır. Uçuş fiziği, algılama, görev FSM'i ve şartname hakemi ayrı süreçlerde deterministik olarak çalışır:

```mermaid
flowchart LR
    subgraph PHY["Uçuş Fiziği & Görev Katmanı (200 Hz)"]
        JSB["JSBSim 6-DoF\n(Talon 1400 XML + 4S İtki)"]
        PID["Güdüm & Görev FSM\n(Kilitlenme / Kamikaze / HSS)"]
        JDG["Bağımsız Şartname Hakemi\n(6.1.1 / 6.2 / 6.3 / §9)"]
        JSB <--> PID
        PID --> JDG
    end

    subgraph UE["Unreal Engine 5.7 (Görselleştirme & Sensör)"]
        BR["ATalonFlightBridgeActor\n(UDP 5505 Giriş / 5506 Çıkış)"]
        CAM["BP_IMX477CameraRig\n(12.3 MP, -10° Montaj, Distorsiyon)"]
        STR["ATalonCameraStreamActor\n(RTP/UDP 5600 H.264 + TCP 5510 JPEG)"]
        MGR["Görev Yöneticileri & Broadcast OSD\n(LockOn / Kamikaze / HSS)"]
        BR --> CAM --> STR
        BR --> MGR
    end

    subgraph EXT["Embedded & AI Ekipleri"]
        ROS["ROS 2 Jazzy Köprüsü\n(MAVROS / ArduPilot SITL)"]
        AI["AI Algılayıcı Düğümü\n(YOLO / RT-DETR + SAHI + QR)"]
    end

    JSB -- "UDP 5505 (Ownship 6-DoF)\nUDP 5509 (Rakipler)" --> BR
    STR -- "RTP/UDP 5600 (H.264)\nTCP 5510 (Ham JPEG)" --> AI
    STR -- "RTP/UDP 5600" --> ROS
    BR -- "UDP 5506 (50 Hz Telemetri)" --> ROS
    AI -- "UDP 5512 (LockOn AH)\nUDP 5514 (Kamikaze QR)" --> PID
    PID -- "UDP 5508 / 5511 / 5513 (Durum & OSD)" --> MGR
    MGR -- "UDP 5507 (Ground-Truth Oracle)" --> JDG
```

### Ağ Port Haritası (Çakışmasız Ayrım)

| Port | Protokol | Yön | İçerik |
|---|---|---|---|
| `5505` | UDP | JSBSim / SITL → UE5 | Ownship Talon 1400 6-DoF konum, yönelim, hız, kontrol yüzeyleri, RPM |
| `5506` | UDP | UE5 → ROS 2 / YKİ | 50 Hz ownship telemetri JSON (NED/ENU seçilebilir) |
| `5507` | UDP | UE5 → Hakem / Veri Kaydı | Senkronize Yer Gerçeği (`ground_truth_oracle`) — algılayıcıya verilmez |
| `5508` | UDP | Kilitlenme Runner → UE5 | Canlı `AH` kutusu, FSM, sunucu saati, SAHI parça tarama bilgisi |
| `5509` | UDP | Multi-JSBSim → UE5 | Rakip 1 (Kırmızı) ve Rakip 2 (Mavi) 6-DoF uçuş verisi |
| `5510` | TCP | UE5 → Vision / AI | Ham IMX477 JPEG akışı (`TJPG` 28-byte başlık, sıfır HUD kirliliği) |
| `5511` | UDP | HSS Runner → UE5 | Dinamik HSS bölgeleri, ihlal süresi ve Failsafe durumu |
| `5512` | UDP | Harici AI → LockOn Runner | AI ekibinin YOLO / RT-DETR + SAHI tespit kutuları |
| `5513` | UDP | Kamikaze Runner → UE5 | Dalış FSM, QR tespit/çözüm, `Nz` ve hakem skoru |
| `5514` | UDP | Harici AI → Kamikaze Runner | AI ekibinin harici QR tespit/okuma çıktıları |
| `5600` | RTP/UDP | UE5 → ROS 2 / QGC / VLC | Düşük gecikmeli H.264 kamera yayını (NVENC / VideoToolbox / x264) |

---

## 2. Unreal Engine ↔ ArduPilot Bağlantı Yolları Karşılaştırması (Görev Belgesi §6)

Sabit kanatlı İHA'nın ArduPilot/ArduPlane SITL ile Unreal Engine 5.7'ye bağlanması için iki uygulanabilir teknik yol değerlendirilmiştir:

| Kriter | Yol 1 (Seçilen): **UE5.7 + JSBSim (200 Hz) + ROS 2 / MAVROS / ArduPlane SITL** | Yol 2 (Alternatif): **UE5 + AirSim / Colosseum / ArduPilot JSON Plugin** |
|---|---|---|
| **UE 5.7 & macOS/Win64 Uyumu** | **Tam uyumlu** (native `TalonControls` C++ eklentisi, UE 5.7.1, Apple Silicon & Win64) | Orijinal Microsoft AirSim arşivlendi (UE 4.27); Colosseum fork'ları UE 5.7'de yüksek bakım/derleme riski taşır |
| **Uçuş Fiziği Kaynağı** | **JSBSim 6-DoF** (endüstri standardı sabit kanat aerodinamiği, ArduPlane SITL'in resmi desteklediği FDM; `talon1400.xml` doğrudan paylaşılabilir) | AirSim'in dahili basitleştirilmiş fiziği (multirotor odaklı; sabit kanat aerodinamiği sınırlı) veya harici ArduPilot JSON köprüsü |
| **Gecikme (Uçtan Uca)** | Yerel UDP telemetri `< 2 ms`; RTP/UDP H.264 kamera `~35–60 ms` (`640×480`–`1280×960 @ 25 FPS`) | RPC/TCP görüntü aktarımı `~60–140 ms`; yüksek çözünürlükte FPS düşüşü belirgin |
| **Determinizm & Tekrarlanabilirlik** | **Birebir deterministik** (`200 Hz` sabit adım, `seed` ile koşular arası `0.000 m` fark doğrulandı) | Unreal kare hızına bağlı fizik adımında koşular arası sapma oluşabilir |
| **Embedded & AI Ekibi Ayrımı** | Ham kamera (`5600`/`5510`), telemetri (`5506`) ve harici AI (`5512`/`5514`) standart ROS 2 / UDP soketleriyle tamamen ayrık | AirSim API'sine bağımlılık oluşur; sahada Jetson/RPi üzerine birebir taşınması zorlaşır |
| **Risk / Sınırlama** | ArduPlane SITL ↔ JSBSim canlı döngüsü Embedded ekibiyle Ubuntu VM üzerinde entegre edilmelidir | UE 5.7 güncellemelerinde eklenti kırılma riski ve sabit kanat G-Force/stall doğruluğu zayıftır |

**Karar:** Sabit kanat aerodinamik doğruluğu, UE 5.7 uyumu, 0 sapmalı tekrarlanabilirlik ve ArduPlane SITL'in JSBSim ile yerel uyumu nedeniyle **Yol 1** seçilmiş ve uygulanmıştır.

---

## 3. Bilinen Sınırlar ve İlk Hata / Risk Listesi (Dürüstlük Beyanı)

Simülasyon çıktılarının yanlış yorumlanmaması için bilinen tüm sınırlar ve açık maddeler aşağıda kayıt altına alınmıştır:

1. **Aerodinamik ve Atalet Türevleri (`[ASSUMPTION]`):**
   - `Sim/JSBSim/aircraft/talon1400/talon1400.xml` dosyasında kütle (`2.20 kg`), açıklık (`1305 mm`), kanat alanı (`27.5 dm²`), CG (`63 mm`) ve airfoil (`E205`) güncel verilere göre girilmiştir; ancak stabilite/sönüm türevleri ve atalet tensörü (`Ixx/Iyy/Izz`) gerçek uçuş testinden sistem tanılama (system identification) yapılana kadar `[ASSUMPTION]` etiketlidir.
2. **Gerçek Kamera QR Okuma Mesafesi ve Optik Bozulmalar:**
   - Simülasyondaki QR okuma mesafesi; gerçek fiziksel IMX477 lensinin MTF keskinliğini, titreşim kaynaklı hareket bulanıklığını (motion blur), otomatik pozlama gecikmesini ve güneş parlamasını tek başına kanıtlamaz. Fiziksel kamera ile saha ölçümü zorunludur.
3. **Klasik CV vs Öğrenilmiş AI Modeli:**
   - Yerleşik `vision_detector.py` (KTR §4.1 klasik HSV + adaptif 4/9/12 parça tarama) sentetik yüksek kontrastlı rakiplerde çalışır; gerçek gökyüzü/bulut/ters ışık koşulları için AI ekibinin eğiteceği modelin (`UDP 5512`) canlı döngüde doğrulanması gerekir.
4. **Sunucu Paket Gecikmesi (`packet_delay_ms`):**
   - Yerel testlerde hakem/sunucu paketi yerel süreçte oluşturulur; dolayısıyla ölçülen gecikme gerçek yarışma Wi-Fi/telemetri ağı gecikmesini temsil etmez.
5. **Bilinen Küçük Teknik Notlar:**
   - `Saved/LockOnMissionBuild/screenshots/LockOn_NoseCam_DualRivals.png` eski bir kurulum koşusundan siyah kare kaldığı için `test_lockon_mission.py` içindeki eski görsel dosya kontrolünü tetiklemektedir; Unreal Editor içinde yeni 4K snapshot alındığında güncellenebilir.
   - Embedded ekibiyle canlı **ArduPlane SITL ↔ MAVROS ↔ `ros2_unreal_bridge_node.py`** kapalı döngü doğrulaması Etap 4 entegrasyon aşamasında birlikte tamamlanacaktır.
