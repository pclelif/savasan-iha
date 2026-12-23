# IMX477 Burun Kamerası Optik Modeli ve Kalibrasyon Özeti (`L_CameraTest`)

## 1. Unreal Varlıkları ve Test Sahnesi

- **Test haritası:** `/Game/Talon1400/L_CameraTest` (`Content/Talon1400/L_CameraTest.umap`)
- **Yeniden kullanılabilir kamera düzeneği:** `/Game/Talon1400/BP_IMX477CameraRig`
- **Lens distorsiyonu post-process shader:**
  - Ana materyal: `/Game/Talon1400/Materials/M_IMX477_LensDistortion` (`BL_SCENE_COLOR_BEFORE_DOF`)
  - Düzenlenebilir örnek: `/Game/Talon1400/Materials/MI_IMX477_LensDistortion`
- **Önizleme Render Target:** `/Game/Talon1400/RT_IMX477_Preview` (`640 × 480` RGBA8)
- **Tam çözünürlük Render Target:** `/Game/Talon1400/RT_IMX477_FullResolution` (`4056 × 3040` RGBA8, `12.33 MP`)
- **Uçak modeli:** `/Game/Talon1400/BP_Talon1400` (14 ayrı Static Mesh bileşeni ve materyal korunmuştur)
- **Aydınlatılmış temel uçak test sahnesi:** `/Game/Talon1400/L_TalonTest`

`L_CameraTest` sahnesinde Talon 1400 dünya orijininde `(0, 0, 0)` `+X` yönüne bakar; kamera optik orijininden `5 m`, `15 m` ve `30 m` eğik mesafelerde yerleştirilmiş üç adet `2 m × 2 m` boyutunda `4 × 4` satranç tahtası hedefi, `2 m / 10 m` referans ızgaralı nötr zemin ve dengeli gün ışığı aydınlatması bulunur.

---

## 2. Bileşen Yerleşimi, Koordinat Eksenleri ve Montaj

- **Koordinat konvansiyonu:** Unreal santimetre — **`+X` ileri (burun)**, **`+Y` sağ (yanal)**, **`+Z` yukarı**.
- **`Talon 1400`'e göre montaj pozu:**
  - Konum: **`(42.826, 0, 0) cm`** — **`[ASSUMPTION]`** (`Fuselage` mesh `+X` sınırının `0.5 cm` önü; fiziksel cetvel ölçümü sonrası güncellenecektir).
  - Yönelim: **`Roll = 0°, Pitch = -10°, Yaw = 0°`** (`10°` aşağı eğimli) — **`[ASSUMPTION]`** (geçici yan görünüş şemasına göre; fiziksel montaj açısı ölçülünce güncellenecektir).
- **Bağlantı zinciri:** `Talon 1400` → `IMX477 Nose Camera Rig` (`BP_IMX477CameraRig`) → `IMX477 Active Player Camera` (`CineCameraActor`).
- `BP_IMX477CameraRig` içinde hem `IMX477_ViewCamera` (`CineCameraComponent`) hem de `IMX477_SceneCapture` birebir aynı `(42.826, 0, 0) cm` / `(Pitch = -10°, Yaw = 0°, Roll = 0°)` yerel dönüşümünü ve `MI_IMX477_LensDistortion` materyalini paylaşır.
- Tam OpenCV `K` matrisi, distorsiyon vektörleri ve tüm `[ASSUMPTION]` kayıtları için bkz. [05_IMX477_Kalibrasyon.yaml](05_IMX477_Kalibrasyon.yaml).

---

## 3. Sensör, Lens ve Distorsiyon Modellemesi

| Teknik Özellik (SAS Aerospace IMX477-160) | Hedef Değer | Unreal Uygulaması | Durum |
|---|---:|---:|---|
| Sensör modeli | Sony IMX477 CMOS | `CineCameraActor` / `CineCameraComponent` Filmback | Modellendi |
| Çözünürlük / Megapiksel | `4056 × 3040` (`12.33 MP`) | `RT_IMX477_FullResolution` (`4056 × 3040`), `RT_IMX477_Preview` (`640 × 480`), en-boy `1.33421` | Birebir |
| Piksel boyutu | `1.55 × 1.55 µm` | Aktif sensör ızgarası: `4056 × 1.55 µm = 6.2868 mm`, `3040 × 1.55 µm = 4.7120 mm` | Türetilmiş birebir |
| Aktif sensör diyagonali | `7.9 mm` (`7.857 mm` aktif) | `Filmback = 6.2868 × 4.7120 mm` (`diag = 7.8566 mm`) | Birebir |
| Diyafram | `f/2.2` | `CurrentAperture = 2.2`, hiperodak manuel odak `300 cm` | Birebir |
| Yatay Görüş Açısı (HFOV) | `118°` | Ön-warp `123.80°` (`focal = 1.6784 mm`) → distorsiyon sonrası etkin **`118.00°`** | Birebir |
| Dikey Görüş Açısı (VFOV) | `87°` | Distorsiyon sonrası etkin **`96.65°`** (pinhole `102.56°`'den iyileştirildi) | `<%16` tek geçişli radyal sınır* |
| Diyagonal Görüş Açısı (DFOV) | `160°` | Distorsiyon sonrası etkin **`133.71°`** (pinhole `128.64°`'den iyileştirildi) | `<%16` tek geçişli radyal sınır* |
| Görüntü distorsiyonu | `< %16` | `MI_IMX477_LensDistortion` radyal fıçı distorsiyonu (`Scale = 0.69041`, `K1 = 0.19823`, `SMIA TV ≈ %15.5 < %16`) | Parametrik (`<%16`), OpenCV katsayılarına hazır |

*\*Optik not:* Radyal simetrik tek bir lens aynı anda `118° HFOV`, `87° VFOV`, `160° DFOV` ve `<%16` SMIA TV distorsiyonunu eş zamanlı sağlayamaz (`118° H`'de `87° V / ~151° D` veren balık gözü modeli doğası gereği `~%30` SMIA TV distorsiyonu üretir). Aktif profil **birebir `118.0°` HFOV** ve köşe kırpması olmadan **`%15.5 < %16` SMIA TV distorsiyonunu** uygular. Tüm katsayılar (`EnableDistortion`, `DistortionScale`, `DistortionK1`, `DistortionK2`, `SensorAspectRatio`) `MI_IMX477_LensDistortion` üzerinde açıktır; fiziksel IMX477-160 kartı OpenCV satranç tahtası ile kalibre edildiğinde ölçülen değerler doğrudan girilebilir.

---

## 4. Kamera Görünümleri ve Canlı Yayın Mimarisi

- **Görünüm geçişi (`C` tuşu):** `TalonControlsComponent::ToggleCameraView()`, burun kamerası (`NoseCameraView`) ile dış takip kamerası (`TalonExternalView`) arasında yumuşak geçiş yapar.
- **Uçuş yayını zamanlaması ve `RTP/UDP 5600` H.264 aktarımı:** `L_FlightTest`, `/Game/Talon1400/RT_IMX477_Stream` (varsayılan `640 × 480`, 1:1 YOLO letterbox uyumlu; `960 × 720` ve `1280 × 960` profilleri yapılandırılabilir) hedefini kullanır. `ATalonCameraStreamActor`, asenkron GPU okuması (`FRHIGPUTextureReadback`) ile ham kareleri `ffmpeg` üzerinden düşük gecikmeli H.264 (`h264_nvenc` / `h264_videotoolbox` / `libx264`, `B-frame = 0`, `25 FPS`, `1.5 Mbps`, `RTP/UDP 5600`) olarak yayınlar. ROS 2 Jazzy (`Sim/ros2_unreal_bridge_node.py`), QGroundControl, GStreamer ve VLC ile doğrudan uyumludur.
- **İsteğe bağlı `TCP 5510` Ham JPEG:** Kilitlenme ve Kamikaze görev testleri için desteklenir; bağlı TCP istemcisi yokken JPEG kodlama tamamen devre dışı kalır (sıfır CPU yükü).

---

## 5. Doğrulama Özeti

- `CineCameraComponent` (`IMX477 Active Player Camera` ve `BP_IMX477CameraRig.IMX477_ViewCamera`): `6.2868 × 4.7120 mm` filmback, `focal = 1.6784 mm`, `f/2.2`, `300 cm` odak, ön-warp `123.80°` → etkin `118.00°` HFOV.
- Geçici `+30°` uçak sapmasında kamera takip hatası: **`0.000000 cm`**.
- PIE `CineCameraActor`, `SceneCaptureComponent2D` ve karşılaştırma kamerası arasında görsel eşlik doğrulanmıştır.
- Fiziksel IMX477-160 modülünden gerçek OpenCV kalibrasyon katsayıları alınana kadar distorsiyon modeli parametrik ön-kalibrasyon taban çizgisi olarak değerlendirilmelidir.
