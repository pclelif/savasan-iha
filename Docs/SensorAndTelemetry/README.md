# Talon 1400 — Koordinat Sistemleri, Sensör Üretimi ve İzlenebilirlik

Bu doküman, Talon 1400 simülasyon hattında (**JSBSim 6-DoF → Unreal Engine 5.7 → ROS 2**) kullanılan koordinat sistemlerini, başlangıç noktasını (origin), üretilen sentetik sensör verilerini ve durum/kontrol izlenebilirlik matrisini tanımlar.

---

## 1. Koordinat Sistemleri ve Başlangıç Noktası (Origin)

### 1.1 Başlangıç Noktası (Origin)
| Katman | Başlangıç Noktası | Kaynak / Durum |
|---|---|---|
| **Coğrafi Origin (WGS84)** | `lat0 = 39.9208° N`, `lon0 = 32.8541° E` | `Sim/JSBSim/aircraft/talon1400/reset_catapult.xml` — `[ASSUMPTION]` (Ankara nominal test sahası) |
| **Kalkış Başlangıç İrtifası ve Yönelimi** | `alt_agl = 2.0 m` (`Confirmed`), `pitch = +12.0°` (`[ASSUMPTION]`), `roll = 0°`, `yaw = 0°` (Kuzey) | `reset_catapult.xml` |
| **Yerel 3D Dünya Orijini `(0, 0, 0)`** | Kalkış anındaki `(lat0, lon0)` noktası düz teğet düzlemde `(North = 0, East = 0)`, yer düzlemi `Alt_AGL = 0 m` | `Sim/stream_to_unreal.py` |
| **Unreal Dünya Orijini** | `ATalonFlightBridgeActor::OriginWorldCm = (0, 0, 0)` cm (standby uçak pozisyonu `(0, 0, 200) cm`) | `TalonFlightBridgeActor.h` |
| **Gövde Yapısal Referansı (JSBSim)** | Burun ucu `(0, 0, 0)`, `+X` geriye, `+Y` sağa, `+Z` yukarı; CG/AERORP `333 mm` (`270 + 63 mm`) | `Sim/JSBSim/aircraft/talon1400/talon1400.xml` |
| **Burun Kamera Montajı (IMX477)** | Gövde merkezine göre `(42.826, 0, 0) cm`, `Roll = 0°, Pitch = -10°, Yaw = 0°` | `Docs/Camera/IMX477_Calibration.yaml` (`[ASSUMPTION]`) |

### 1.2 Eksen Dönüşümleri
| Çerçeve | +X | +Y | +Z | Kullanıldığı Yer |
|---|---|---|---|---|
| **World NED** (Havacılık / JSBSim / UDP `5506` varsayılan) | Kuzey (`North`, m) | Doğu (`East`, m) | Aşağı (`Down = -Alt_AGL`, m) | JSBSim, `ATalonFlightBridgeActor` (`bRosTelemetryUseEnu = false`), ArduPilot/MAVLink |
| **World ENU** (ROS 2 REP-103) | Doğu (`East`, m) | Kuzey (`North`, m) | Yukarı (`Up = +Alt_AGL`, m) | `/talon/pose`, `/talon/odom` (`odom` frame), `bRosTelemetryUseEnu = true` |
| **Unreal World** (Sol-el, cm) | Kuzey (`North × 100`) | Doğu (`East × 100`) | Yukarı (`Alt_AGL × 100`) | `L_FlightTest`, `BP_Talon1400` |
| **Body FRD** (Havacılık Gövde) | İleri (Burun) | Sağ Kanat | Aşağı | JSBSim, `p/q/r`, `u/v/w`, `imu_frd`, `mag_frd` |
| **Body FLU** (ROS 2 REP-103 `base_link`) | İleri (Burun) | Sol Kanat (`-Y_FRD`) | Yukarı (`-Z_FRD`) | `/talon/imu`, `/talon/odom` twist, `/talon/mag` |
| **Kamera Optik Çerçevesi** (`imx477_camera_optical_frame`) | Sağ | Aşağı | İleri (optik eksen) | `/camera/image_raw/compressed`, `/camera/camera_info` |

> **Önemli Tutarlılık Notu:** `ATalonFlightBridgeActor` üzerinde `coord_frame: "ned"` aktifken `z = -Alt_AGL` ve `vz = -ClimbRate` (gerçek NED) gönderilir; ayrıca her pakette işaret belirsizliğini ortadan kaldırmak için `alt_agl` (`+Yukarı`, m) ve `climb_mps` (`+Yukarı`, m/s) alanları açıkça yer alır.

---

## 2. Sentetik Sensör Üretimi (`Sim/sensor_models.py`)

Kamera görüntüsüne (`RTP/UDP 5600` H.264 + `CameraInfo`; eski testler için opsiyonel `TCP 5510` JPEG) paralel olarak tüm aviyonik sensör verileri deterministik tohumlu (`seed = 42`, gürültü aç/kapa destekli) `SyntheticSensorSuite` modülüyle üretilir.

> `[ASSUMPTION]` Aşağıdaki sensör gürültü ve sapma parametreleri genel otopilot-sınıfı (Pixhawk/MEMS) başlangıç varsayımlarıdır; herhangi bir teyit edilmemiş çip modelini iddia etmez ve fiziksel aviyonik envanteri/bench ölçümü tamamlandığında güncellenecektir.

| Sensör | Üretilen Büyüklükler | ROS 2 Topic / Mesaj | Varsayılan Gürültü Modeli (`[ASSUMPTION]`) |
|---|---|---|---|
| **6-Eksen IMU** | 3-eksen özgül kuvvet (`ax, ay, az` m/s²) + 3-eksen açısal hız (`gx, gy, gz` rad/s) + yönelim (FRD & FLU) | `/talon/imu` (`sensor_msgs/Imu`) | İvme: $\sigma = 0.08\text{ m/s}^2$, bias RW $0.002\text{ m/s}^2/\sqrt{\text{s}}$; Jiroskop: $\sigma = 0.0025\text{ rad/s}$, bias RW $5\times 10^{-5}\text{ rad/s}/\sqrt{\text{s}}$ |
| **GNSS / GPS** | Geodezik `lat`, `lon`, `alt_msl` + `vn, ve, vd` | `/talon/gps/fix` (`sensor_msgs/NavSatFix`) | Yatay $\sigma_h = 0.8\text{ m}$, dikey $\sigma_v = 1.5\text{ m}$, hız $\sigma_v = 0.08\text{ m/s}$ |
| **Barometre** | Statik atmosfer basıncı (`Pa`) + ISA barometrik irtifa (`m`) | `/talon/baro/pressure` (`sensor_msgs/FluidPressure`) | $\sigma = 1.5\text{ Pa}$ ($\approx 0.13\text{ m}$), bias RW $0.05\text{ Pa}/\sqrt{\text{s}}$ |
| **Manyetometre** | 3-eksen manyetik alan (`Tesla`, Ankara IGRF referansı $B_{NED} = (25.1, 2.6, 40.3)\,\mu\text{T}$) | `/talon/mag` (`sensor_msgs/MagneticField`) | $\sigma = 0.35\,\mu\text{T}$ |
| **Pitot / Hava Hızı *(opsiyonel, varsayılan KAPALI)*** | Dinamik basınç (`qbar_pa`) + türetilmiş `IAS` (`m/s`) | `/talon/airspeed` (`std_msgs/Float32`, yalnızca `-p enable_pitot:=true` ile) | $\sigma_q = 1.2\text{ Pa}$ — uçakta harici pitot tüpü teyit edilmeden kapalı tutulur |
| **Burun Kamera (IMX477)** | `960 × 720` *(ayarlanabilir 4:3)* canlı H.264 (`RTP/UDP 5600`, 25 Hz, `2.5 Mbps`) + `CameraInfo` *(opsiyonel eski `TCP 5510` JPEG)* | `/camera/image_raw` (`bgr8`), `/camera/image_raw/compressed` *(abone varken, asenkron)*, `/camera/camera_info` | Parametrik `%15.5 < %16` radyal distorsiyon (`MI_IMX477_LensDistortion`) |

---

## 3. Tam İzlenebilirlik Matrisi

| Kategori | Parametreler | JSBSim → UE (`UDP 5505`) | UE → Dış Sistem (`UDP 5506`) | ROS 2 Topic | Unreal HUD (`L_FlightTest`) |
|---|---|---|---|---|---|
| **Konum** | Yerel `N, E, Alt` (m), Geodezik `lat, lon, alt_msl` | `n, e, alt, alt_msl, lat, lon, origin_lat, origin_lon` | `x, y, z, alt_agl, alt_msl, lat, lon, origin_lat, origin_lon` | `/talon/pose`, `/talon/odom`, `/talon/gps/fix` | `ALT AGL`, `N`, `E` |
| **Hız** | Dünya `Vn, Ve, Vu` + Gövde `u, v, w` + Hava hızı `IAS` | `vn, ve, vu, u_mps, v_mps, w_mps, vt_mps, ias_kmh` | `vx, vy, vz, climb_mps, u, v, w, vt_mps, ias_kmh` | `/talon/odom`, `/talon/airspeed` | `AIRSPEED` (km/h & m/s), `CLIMB` |
| **Yönelim** | Euler `roll, pitch, yaw` (deg) + Quaternion | `roll, pitch, yaw` | `roll, pitch, yaw` | `/talon/pose`, `/talon/odom`, `/talon/imu` | `PITCH`, `ROLL`, `HDG` |
| **Açısal Hız** | Gövde `p, q, r` (°/s ve rad/s) | `p_dps, q_dps, r_dps` | `p_dps, q_dps, r_dps` | `/talon/odom` (`twist.angular`), `/talon/imu` | `P`, `Q`, `R` (°/s) |
| **İvme / Yük Faktörü** | 3-eksen `nx, ny, nz` (G) ve IMU `ax, ay, az` (m/s²) | `nx, ny, nz` | `nx, ny, nz` | `/talon/imu`, `/talon/sensors_json` | `G-FORCE (Nz)` |
| **Aerodinamik & Atmosfer** | `alpha, beta` (°), `baro_pa`, `qbar_pa` | `alpha, beta, baro_pa, qbar_pa` | `alpha, beta, baro_pa, qbar_pa` | `/talon/baro/pressure`, `/talon/telemetry_json` | `AOA (ALPHA)` |
| **Kontrol Yüzeyleri** | Normalize komut (`-1..+1`) + Fiziksel sapma (`±15°`) | `ail, elev, rud, ail_l_deg, ail_r_deg, vtail_l_deg, vtail_r_deg` | `ail, elev, rud, ail_l_deg, ail_r_deg, vtail_l_deg, vtail_r_deg` | `/talon/telemetry_json` | 3D menteşe animasyonu + `AIL L/R`, `VT L/R` barları |
| **Gaz & İtki** | Gaz (`0..1`), `RPM`, itki (`N`), şaft gücü (`W`) | `thr, rpm, thrust_n, power_w` | `thr, rpm, thrust_n, power_w` | `/talon/telemetry_json` | `RPM` göstergesi, `THR%` |
| **Zaman & Faz** | Sıra no, simülasyon zamanı, duvar saati, uçuş fazı | `t, phase` | `seq, sim_time, wall_time, connected, phase` | Tüm mesaj `header.stamp` + `/talon/telemetry_json` | `T+...s`, `PHASE`, bağlantı durumu |

---

## 4. Kullanım ve Doğrulama

```bash
# 1. JSBSim -> Unreal canlı akış (+ opsiyonel CSV kayıt)
./Sim/run_live_flight.sh --loop --record-csv Sim/results/live_flight_6dof.csv

# 2. macOS / harici alıcı ile canlı telemetri + sentetik sensör + kamera kontrolü
./Sim/run_receiver.sh --telemetry-only --record-jsonl Sim/results/live_sensors.jsonl

# 3. Ubuntu 24.04 ROS 2 Jazzy köprüsü (RTP/UDP 5600 H.264 kamera + tüm sensör & odometri topic'leri)
# GStreamer gereksinimleri (Ubuntu'da bir kez):
# sudo apt install -y python3-gi gstreamer1.0-tools gstreamer1.0-plugins-base \
#   gstreamer1.0-plugins-good gstreamer1.0-plugins-bad gstreamer1.0-libav
python3 Sim/ros2_unreal_bridge_node.py --ros-args \
  -p camera_transport:=rtp_h264 -p rtp_port:=5600 -p tel_port:=5506 \
  -p enable_sensor_noise:=true -p sensor_noise_seed:=42

# (Eski TCP JPEG yedeği gerekirse):
# python3 Sim/ros2_unreal_bridge_node.py --ros-args \
#   -p camera_transport:=tcp_jpeg -p unreal_host:=192.168.56.1 -p cam_port:=5510 -p tel_port:=5506

# 4. Otomatik birim ve uçtan uca doğrulama testi
Sim/.venv/bin/python Sim/test_sensors_and_telemetry.py
Sim/.venv/bin/python Sim/test_rtp_camera_pipeline.py
```
