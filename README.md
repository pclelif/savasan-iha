# SavasanIHA_SimEngine — Talon 1400 Simülasyon Ortamı (UE 5.7 + JSBSim + ROS 2)

Talon 1400 sabit kanatlı İHA için **Unreal Engine 5.7**, **JSBSim 6-DoF uçuş dinamiği**, **Sony IMX477 burun kamerası** ve **ROS 2 telemetri/kamera köprüsü** simülasyon projesi.

---

## Klasör Yapısı

| Klasör / Dosya | İçerik |
|---|---|
| `SavasanIHA_SimEngine.uproject` | Unreal Engine 5.7 proje dosyası (`TalonControls` C++ eklentisi dahil) |
| `Config/` | Proje, render, input ve başlangıç haritası ayarları |
| `Content/Talon1400/` | `BP_Talon1400`, `BP_IMX477CameraRig`, `BP_TargetAircraft`, mesh'ler, materyaller, Render Target'lar ve test haritaları |
| `Plugins/TalonControls/` | C++ runtime eklentisi (kontrol yüzeyleri, HUD, UDP `5505`/`5506` köprüsü, TCP `5510` JPEG kamera yayını) |
| `Sim/` | JSBSim XML uçak/itki modelleri, canlı uçuş akış scriptleri, sentetik sensörler, ROS 2 köprüsü ve test çıktıları (`Sim/results/`) |
| `Sim/tools/create_flight_test_level.py` | Gerekirse `L_FlightTest` haritasını UE Python ile sıfırdan oluşturan yardımcı script |
| `Docs/` | Teknik dokümantasyon (Kamera kalibrasyonu, Uçuş dinamiği, Sensör/Telemetri, Veri doğrulama listesi) |

---

## İlk Kurulum — Windows (Atölye Bilgisayarı)

### 1. Gereksinimler
- **Unreal Engine 5.7** (Epic Games Launcher)
- **Visual Studio 2022** (*Desktop development with C++* iş yükü + Windows 10/11 SDK) — `TalonControls` C++ eklentisini ilk açılışta derlemek için gerekli
- **Python 3.10+** (kurulumda *"Add python.exe to PATH"* işaretli olsun)

### 2. Unreal Projesini Açma
1. `SavasanIHA_SimEngine.uproject` dosyasına çift tıklayın.
2. İlk açılışta *"Missing SavasanIHA_SimEngine modules (TalonControls). Would you like to rebuild them now?"* uyarısı çıkacaktır → **Yes** tıklayın (~30–60 sn içinde Win64 için derlenir ve editör açılır).
3. Windows Güvenlik Duvarı ağ izni sorarsa **Allow / İzin Ver** seçin (`UDP 5505/5506`, `TCP 5510` için).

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
| `/Game/Talon1400/L_FlightTest` | Canlı 6-DoF JSBSim uçuş arenası (`UDP 5505` giriş, `UDP 5506` telemetri çıkış, `TCP 5510` JPEG kamera akışı) |
| `/Game/Talon1400/L_TargetTrackingTest` | İki uçaklı hava-hava hedef karşılaşması, IMX477 projeksiyonu, oracle kilit ölçümü ve `UDP 5507` hedef durumu |

### Klavye Kısayolları (`L_TalonTest`, `L_FlightTest` & `L_TargetTrackingTest`)
- **`I` / `K`**: Elevator (V-tail yukarı / aşağı)
- **`J` / `L`**: Aileron (sola / sağa yatış)
- **`U` / `O`**: Rudder (V-tail diferansiyel sapma)
- **`P`**: Pervane aç / kapat
- **`R`**: Sıfırla (Reset)
- **`H`**: Uçuş HUD aç / kapat
- **`C`**: Hedef takip sahnesinde IMX477 ↔ Chase Cam ↔ Air-to-Air kamera çevrimi; diğer haritalarda burun/Chase geçişi
- **`SPACE`**: Hedef takip senaryosunu başlat/duraklat; `T` kamera retikülünü/hedef kutusunu, `H` HUD'ı aç/kapat

Hedef takip sahnesinin kilit ölçümü şu anda sahne geometrisinden üretilen ground-truth oracle referansıdır; görüntü algılayıcı sonucu değildir. `pursuit` JSBSim profili de hedefin dünya koordinatlarını `UDP 5507` üzerinden alır ve kamera algısını atlar. Doğruluk sınırları ve sahne kapsamı için [hedef takip notlarına](Docs/TargetTracking/README.md) bakın.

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

### 2. Telemetri + Sentetik Sensör + Kamera Alıcı Testi
**Windows:**
```bat
Sim\run_receiver.bat --telemetry-only
Sim\run_receiver.bat --save-frame Sim\results\tcp_live_frame.jpg
```

**macOS:**
```zsh
./Sim/run_receiver.sh --telemetry-only
./Sim/run_receiver.sh --save-frame Sim/results/tcp_live_frame.jpg
```

### 3. JSBSim Uçuş Test Paketi ve Otomatik Doğrulama
**Windows:**
```bat
Sim\run_flight_tests.bat
Sim\.venv\Scripts\python.exe Sim\test_sensors_and_telemetry.py
```

**macOS:**
```zsh
Sim/.venv/bin/python Sim/run_flight_tests.py
Sim/.venv/bin/python Sim/test_sensors_and_telemetry.py
```

### 4. Ubuntu ROS 2 Köprüsü
```bash
python3 Sim/ros2_unreal_bridge_node.py --ros-args \
  -p unreal_host:=<UNREAL_PC_IP> -p cam_port:=5510 -p tel_port:=5506
```

---

## Teknik Dokümantasyon

- **Kamera & Optik Kalibrasyon:** [Docs/Camera/README.md](Docs/Camera/README.md) · [IMX477_Calibration.yaml](Docs/Camera/IMX477_Calibration.yaml)
- **Uçuş Dinamiği & JSBSim:** [Docs/FlightDynamics/README.md](Docs/FlightDynamics/README.md) · [Talon1400_JSBSim_XML_Icerik_Rehberi.docx](Docs/FlightDynamics/Talon1400_JSBSim_XML_Icerik_Rehberi.docx)
- **Koordinatlar, Sensörler & Telemetri:** [Docs/SensorAndTelemetry/README.md](Docs/SensorAndTelemetry/README.md)
- **Veri & Varsayım Doğrulama Listesi:** [Docs/talon1400_veri_dogrulama_listesi.md](Docs/talon1400_veri_dogrulama_listesi.md)
