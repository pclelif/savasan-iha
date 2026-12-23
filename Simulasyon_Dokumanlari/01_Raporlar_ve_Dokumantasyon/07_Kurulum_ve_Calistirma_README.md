# SavasanIHA_SimEngine — Talon 1400 Kurulum ve Çalıştırma Rehberi (UE 5.7 + JSBSim + ROS 2)

Talon 1400 sabit kanatlı İHA için **Unreal Engine 5.7**, **JSBSim 6-DoF uçuş dinamiği**, **Sony IMX477 burun kamerası** ve **ROS 2 telemetri/kamera köprüsü** simülasyon projesi.

> **Kaynak Kod Deposu:** Simülasyon kaynak kodları, Unreal Engine projesi ve Python betikleri `SavasanIHA_SimEngine` deposundadır:
> ```bash
> git clone https://github.com/pclelif/savasan-iha.git SavasanIHA_SimEngine
> cd SavasanIHA_SimEngine
> ```

---

## Klasör Yapısı

| Klasör / Dosya | İçerik |
|---|---|
| `SavasanIHA_SimEngine.uproject` | Unreal Engine 5.7 proje dosyası (`TalonControls` C++ eklentisi dahil) |
| `Config/` | Proje, render, input ve başlangıç haritası ayarları |
| `Content/Talon1400/` | `BP_Talon1400`, `BP_IMX477CameraRig`, `BP_TargetAircraft`, mesh'ler, materyaller, Render Target'lar ve test haritaları |
| `Plugins/TalonControls/` | C++ runtime eklentisi (kontrol yüzeyleri, HUD, UDP `5505`/`5506` köprüsü, `RTP/UDP 5600` H.264 + opsiyonel `TCP 5510` kamera yayını) |
| `Sim/` | JSBSim XML uçak/itki modelleri, canlı uçuş akış scriptleri, sentetik sensörler, ROS 2 köprüsü ve test çıktıları (`Sim/results/`) |
| `Sim/tools/create_flight_test_level.py` | Gerekirse `L_FlightTest` haritasını UE Python ile sıfırdan oluşturan yardımcı script |
| `Docs/` | Teknik dokümantasyon (Kamera kalibrasyonu, Uçuş dinamiği, Sensör/Telemetri, Veri doğrulama listesi) |

---

## İlk Kurulum — Windows (Atölye Bilgisayarı)

### 1. Gereksinimler
- **Unreal Engine 5.7** (Epic Games Launcher)
- **Visual Studio 2022** (*Desktop development with C++* iş yükü + Windows 10/11 SDK) — `TalonControls` C++ eklentisini ilk açılışta derlemek için gerekli
- **Python 3.10+** (kurulumda *"Add python.exe to PATH"* işaretli olsun)
- **FFmpeg** (RTP/UDP H.264 donanım NVENC/x264 kamera yayını için: `winget install Gyan.FFmpeg` veya `ffmpeg.exe` dosyasını `Sim\bin\` klasörüne koyun)

### 2. Unreal Projesini Açma
1. `SavasanIHA_SimEngine.uproject` dosyasına çift tıklayın.
2. İlk açılışta *"Missing SavasanIHA_SimEngine modules (TalonControls). Would you like to rebuild them now?"* uyarısı çıkacaktır → **Yes** tıklayın (~30–60 sn içinde Win64 için derlenir ve editör açılır).
3. Windows Güvenlik Duvarı ağ izni sorarsa **Allow / İzin Ver** seçin (`UDP 5505/5506/5600`, `TCP 5510` için).

### 3. Python Sanal Ortamını Kurma
Proje klasöründe bir **Command Prompt** veya **PowerShell** açıp şu komutu çalıştırın:
```bat
Sim\setup_venv.bat
```
*(Bu script `Sim\.venv` ortamını oluşturur ve `Sim\requirements.txt` paketlerini kurar: `jsbsim`, `matplotlib`, `numpy`, `PyYAML`.)*

---

## İlk Kurulum — macOS

- **Unreal Engine 5.7** ve **Xcode** kurulu olmalıdır.
- Python ortamı yoksa oluşturmak için:
  ```zsh
  python3 -m venv Sim/.venv
  Sim/.venv/bin/pip install -r Sim/requirements.txt
  ```

---

## Haritalar ve Klavye Kısayolları (PIE)

| Harita | Amaç |
|---|---|
| `/Game/Talon1400/L_TalonTest` | Varsayılan başlangıç haritası — Talon 1400 yer testi, kontrol yüzeyleri ve pervane testi |
| `/Game/Talon1400/L_CameraTest` | IMX477 burun kamerası optik/distorsiyon ve 5 m / 15 m / 30 m hedef test sahası |
| `/Game/Talon1400/L_FlightTest` | Canlı 6-DoF JSBSim uçuş arenası (`UDP 5505` giriş, `UDP 5506` telemetri çıkış, `RTP/UDP 5600` H.264 kamera akışı + opsiyonel eski `TCP 5510`) |
| `/Game/Talon1400/L_TargetTrackingTest` | İki uçaklı hava-hava hedef karşılaşması (bizim uçak sabit/standby kamera test tezgâhı), IMX477 projeksiyonu ve oracle referans ölçümü |
| `/Game/Talon1400/L_LockOnTest` | **Kilitlenme Görevi Sahnesi** — Çift/üçlü canlı 6-DoF JSBSim uçuşu (Kırmızı Rakip 1 + opsiyonel Mavi Rakip 2), gerçek kamera CV / harici AI algılayıcı (`UDP 5508/5512`), KTR §4.1 PID güdüm ve TEKNOFEST 2026 §6.1.1 Hakem Doğrulayıcı |
| `/Game/Talon1400/L_FailsafeTest` | **Failsafe & HSS Sahnesi** — Kapaksız Fresnel hava sahası sınırları ve zemin halkaları (`UDP 5511`), havacılık etiketleri, 2B YKİ taktik mini-harita, KTR §5 yerel kaçınma güdümü ve Şartname §9 Failsafe testleri (RTL, Flight Terminate, Geofence, Watchdog) |
| `/Game/Talon1400/L_KamikazeTest` | **Kamikaze QR Dalış Sahnesi** — `2 m × 2 m` ISO 18004 yer QR hedefi + 4 × `45°` `3 m` kalkan duvarı, `RT_IMX477_Kamikaze` (`1600×1200 @ 10 FPS`, `TCP 5510`), gerçek piksel Reed-Solomon / OpenCV QR okuma, KTR §4.2 6-DoF dalış & G-sınırlı pas geçme (`UDP 5513`) ve TEKNOFEST 2026 §6.2 Hakem Doğrulayıcı |

### Klavye Kısayolları (`L_TalonTest`, `L_FlightTest` & `L_TargetTrackingTest`)
- **`I` / `K`**: Elevator (V-tail yukarı / aşağı)
- **`J` / `L`**: Aileron (sola / sağa yatış)
- **`U` / `O`**: Rudder (V-tail diferansiyel sapma)
- **`P`**: Pervane aç / kapat
- **`R`**: Sıfırla (Reset)
- **`H`**: Uçuş HUD aç / kapat
- **`C`**: Hedef takip sahnesinde IMX477 ↔ Chase Cam ↔ Air-to-Air kamera çevrimi; diğer haritalarda burun/Chase geçişi
- **`SPACE`**: Hedef takip senaryosunu başlat/duraklat; `T` kamera retikülünü/hedef kutusunu, `H` HUD'ı aç/kapat

Hedef takip sahnesinin kilit ölçümü şu anda sahne geometrisinden üretilen ground-truth oracle referansıdır; görüntü algılayıcı sonucu değildir. `pursuit` JSBSim profili de hedefin dünya koordinatlarını `UDP 5507` üzerinden alır ve kamera algısını atlar. Doğruluk sınırları ve sahne kapsamı için `SavasanIHA_SimEngine` deposundaki `Docs/TargetTracking/README.md` dosyasına bakın.

---

## Çalıştırma Komutları

### 1. Canlı JSBSim → Unreal Engine Uçuşu (`L_FlightTest`)
Önce Unreal Editor'de `/Game/Talon1400/L_FlightTest` haritasını açıp **Play (PIE)** basın. Ardından terminalde:

**Windows:**
```bat
Sim\run_live_flight.bat --loop
Sim\run_live_flight.bat --wind-mps 4.0
Sim\run_live_flight.bat --mode replay --csv Sim\results\catapult_cruise_calm.csv
```

**macOS:**
```zsh
./Sim/run_live_flight.sh --loop
./Sim/run_live_flight.sh --wind-mps 4.0
./Sim/run_live_flight.sh --mode replay --csv Sim/results/catapult_cruise_calm.csv
```

### 2. Telemetri + Sentetik Sensör + RTP/UDP Kamera Alıcı Testi
**Windows:**
```bat
Sim\run_receiver.bat --telemetry-only
Sim\run_receiver.bat --transport rtp --rtp-port 5600 --save-frame Sim\results\rtp_live_frame.jpg
Sim\run_receiver.bat --transport rtp --rtp-inspect-only --rtp-port 5600
```

**macOS / Linux:**
```zsh
./Sim/run_receiver.sh --telemetry-only
./Sim/run_receiver.sh --transport rtp --rtp-port 5600 --save-frame Sim/results/rtp_live_frame.jpg
./Sim/run_receiver.sh --transport rtp --rtp-inspect-only --rtp-port 5600
```
*(Eski TCP `5510` JPEG testi için `--transport tcp --host 192.168.56.1 --cam-port 5510` kullanılabilir.)*

### 3. JSBSim Uçuş Test Paketi ve Otomatik Doğrulama
**Windows:**
```bat
Sim\run_flight_tests.bat
Sim\.venv\Scripts\python.exe Sim\test_sensors_and_telemetry.py
Sim\.venv\Scripts\python.exe Sim\test_rtp_camera_pipeline.py
```

**macOS:**
```zsh
Sim/.venv/bin/python Sim/run_flight_tests.py
Sim/.venv/bin/python Sim/test_sensors_and_telemetry.py
Sim/.venv/bin/python Sim/test_rtp_camera_pipeline.py
```

### 4. Havada Çift Uçaklı Otonom Kilitlenme Görevi (`L_LockOnTest`)
Önce Unreal Editor'de `/Game/Talon1400/L_LockOnTest` haritasını açıp **Play (PIE)** basın. Ardından terminalde:
```zsh
# Canlı IMX477 kamera akışı (TCP 5510) + KTR 4.1 CV tespiti + 6-DoF JSBSim otonom kilitlenme
./Sim/run_lockon_mission.sh

# İki rakip (Kırmızı + Mavi) ile çoklu hedef geçişli kilitlenme testi
./Sim/run_lockon_mission.sh --scenario dual_rival_swap --rivals 2 --duration 90

# KTR 8.3 grafik üretimi ve otomatik doğrulama paketi
Sim/.venv/bin/python Sim/tools/analyze_lockon_log.py --latest
Sim/.venv/bin/python Sim/test_lockon_mission.py
```

### 5. Failsafe & HSS (Yasaklı Bölgeler) Testleri (`L_FailsafeTest`)
Önce Unreal Editor'de `/Game/Talon1400/L_FailsafeTest` haritasını açıp **Play (PIE)** basın. Ardından terminalde (veya HUD'daki `Start JSBSim 6-DoF` butonuyla):
```zsh
# Dinamik 3 HSS bölgesinden 6-DoF kaçınma (2 m/s yan rüzgâr)
./Sim/run_hss_failsafe.sh --scenario hss_dynamic_avoidance --wind-mps 2.0

# Tüm 7/7 HSS & Failsafe doğrulama paketi + KTR 8.3 grafik üretimi
Sim/.venv/bin/python Sim/test_hss_failsafe.py
Sim/.venv/bin/python Sim/tools/analyze_hss_log.py --latest
```

### 6. Kamikaze İHA — QR Kod Dalış & Pas Geçme Görevi (`L_KamikazeTest`)
Önce Unreal Editor'de `/Game/Talon1400/L_KamikazeTest` haritasını açıp **Play (PIE)** basın (JSBSim 6-DoF otomatik başlar) veya terminalde çalıştırın:
```zsh
# Canlı UE5 — 45° 3 m duvarlı standart 6-DoF Kamikaze dalışı + ham TCP 5510 piksel QR okuma
./Sim/run_kamikaze_mission.sh

# Açık pist / 4 m/s yan rüzgâr / HSS kaçınmalı Kamikaze / harici AI QR dedektörü (UDP 5514)
./Sim/run_kamikaze_mission.sh --scenario kamikaze_open_runway
./Sim/run_kamikaze_mission.sh --scenario kamikaze_crosswind --wind-mps 4.0
./Sim/run_kamikaze_mission.sh --scenario kamikaze_hss_approach
./Sim/run_kamikaze_mission.sh --detector external --external-det-port 5514

# Tam 8/8 otomatik doğrulama paketi + KTR §8.3.4 6 panelli rapor grafiği
Sim/.venv/bin/python Sim/test_kamikaze_mission.py
Sim/.venv/bin/python Sim/tools/analyze_kamikaze_log.py --latest
```

### 7. Ubuntu 24.04 (VirtualBox Host-Only `192.168.56.101`) ROS 2 Jazzy Köprüsü (RTP/UDP H.264)
Ubuntu VM üzerinde GStreamer paketlerini bir kez kurun:
```bash
sudo apt install -y python3-gi gstreamer1.0-tools gstreamer1.0-plugins-base \
  gstreamer1.0-plugins-good gstreamer1.0-plugins-bad gstreamer1.0-libav
```
Köprüyü başlatın (`/camera/image_raw` `bgr8`, abone varken `/camera/image_raw/compressed`, `/camera/camera_info` + tüm `/talon/*` topic'leri):
```bash
python3 Sim/ros2_unreal_bridge_node.py --ros-args \
  -p camera_transport:=rtp_h264 -p rtp_port:=5600 -p tel_port:=5506
```
- **QGroundControl:** *Settings → Video → UDP h.264 Video Stream*, Port `5600`
- **VLC:** `SavasanIHA_SimEngine` deposundaki `Sim/talon_h264_rtp.sdp` *(veya canlı `Saved/talon_h264_rtp.sdp`)* dosyasını açın
- **Eş zamanlı ROS 2 + QGC/VLC:** Unreal'daki `ATalonCameraStreamActor → ExtraRtpTargets` listesine ikinci hedef (örn. `127.0.0.1:5600` veya `192.168.56.101:5601`) ekleyin (tek GPU encode ile iki hedefe yayın yapar)
- **Eski TCP `5510` yedeği:** `-p camera_transport:=tcp_jpeg -p unreal_host:=192.168.56.1 -p cam_port:=5510`

---

## İlgili Dokümantasyon (Bu Paket ve Kod Deposu)

- **Mimari, ArduPilot Yol Karşılaştırması & Bilinen Sınırlar:** [01_Mimari_ve_ArduPilot_Yol_Karsilastirmasi.md](01_Mimari_ve_ArduPilot_Yol_Karsilastirmasi.md)
- **Tekrarlanabilirlik (Determinizm) Raporu:** [02_Tekrarlanabilirlik_Log_Karsilastirma_Raporu.md](02_Tekrarlanabilirlik_Log_Karsilastirma_Raporu.md)
- **Veri & Varsayım Doğrulama Listesi:** [03_Talon1400_Veri_Dogrulama_Listesi.md](03_Talon1400_Veri_Dogrulama_Listesi.md)
- **Koordinatlar, Sensörler & Telemetri (Embedded Ekibi):** [04_Embedded_Ekibi_Arayuz_ve_Koordinat_Rehberi.md](04_Embedded_Ekibi_Arayuz_ve_Koordinat_Rehberi.md)
- **Kamera & Optik Kalibrasyon:** [05_Kamera_IMX477_Kalibrasyon_Ozeti.md](05_Kamera_IMX477_Kalibrasyon_Ozeti.md) · [05_IMX477_Kalibrasyon.yaml](05_IMX477_Kalibrasyon.yaml)
- **AI Ekibi Veri & Entegrasyon Rehberi:** [06_AI_Ekibi_Veri_ve_Entegrasyon_Rehberi.md](06_AI_Ekibi_Veri_ve_Entegrasyon_Rehberi.md)
- **Ayrıntılı Sahne/Modül Dokümanları (`SavasanIHA_SimEngine` deposu):** `Docs/FlightDynamics/README.md`, `Docs/LockOnMission/README.md`, `Docs/HssFailsafe/README.md`, `Docs/KamikazeMission/README.md`, `Docs/TargetTracking/README.md`
