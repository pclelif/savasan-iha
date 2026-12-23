# AI Ekibi — Ham Görüntü, Etiketleme, Parça Tarama (SAHI) ve Canlı Entegrasyon Rehberi

**Görev Belgesi Karşılığı:** §5 (AI ekibine arayüz) & §7 (Veri bölme kuralları)

---

## 1. Ham Kamera Yayını (Sıfır HUD / Overlay Kirliliği)

Unreal Engine içindeki `BP_IMX477CameraRig` iki ayrı ham akış sunar; ekrandaki HUD, `AV` kutusu ve 3B uçuş izleri bu yayınlara **kesinlikle girmez**:

- **H.264 RTP/UDP (`UDP 5600`):** Düşük gecikmeli video akışı (ROS 2 `/camera/image_raw`, GStreamer, VLC, QGC).
- **Ham JPEG (`TCP 5510`):** 28-byte `"TJPG"` başlık + ham JPEG kareleri (`L_LockOnTest`'te SAHI parça tarama için `1280×960 @ 25 FPS`, `L_KamikazeTest`'te net QR için `1600×1200 @ 10 FPS`).
- **4K Ham Veri Üretimi (`4056×3040` PNG + YOLO `.txt`):** Herhangi bir görev sahnesinde `TAB` çekmecesinden **`Capture 4K + YOLO`** veya **`Capture 4K + QR Label`** butonuna basarak anlık ham kare + otomatik etiket alınabilir. Örnek dosyalar `../04_AI_Ham_Goruntuler_ve_Etiketler/` klasöründedir.

---

## 2. Harici AI Modeli Canlı Kapalı Döngü Bağlantısı

AI ekibinin eğittiği YOLO / RT-DETR / OpenCV modeli simülasyona tek bir JSON paketiyle bağlanır; JSBSim uçağı doğrudan AI modelinin ürettiği kutuya göre sürer ve hakem gerçek yer gerçeğiyle (`HH`) karşılaştırır:

### A. Kilitlenme Görevi (`L_LockOnTest` → `UDP 5512`)
```zsh
./Sim/run_lockon_mission.sh --detector external --external-det-port 5512 --rivals 2
```
Gönderilecek JSON formatı (normalize `[0..1]` UV koordinatları):
```json
{
  "detector_source": "yolov8n_uav",
  "target_id": "rival_1",
  "detected": true,
  "confidence": 0.91,
  "latency_ms": 12.4,
  "ah_box_uv": [0.46, 0.44, 0.54, 0.52],
  "scan_mode": "TILE_3X3",
  "scan_grid": [3, 3],
  "scan_tile_idx": 4,
  "scan_tile_count": 9,
  "scan_tile_uv": [0.30, 0.30, 0.70, 0.70]
}
```
- **Adaptif Parça Tarama (SAHI — 4 / 9 / 12 Parça):** Hedef tam karede görülmediğinde (`detected: false`), `scan_grid` (`[2,2]`, `[3,3]`, `[4,3]`) ve `scan_tile_uv` gönderilirse Unreal burun kamerası OSD'si aktif taranan parçayı canlı vurgular.

### B. Kamikaze QR Görevi (`L_KamikazeTest` → `UDP 5514`)
```zsh
./Sim/run_kamikaze_mission.sh --detector external --external-det-port 5514
```
```json
{
  "detector_source": "jetson_qr_reader",
  "detected": true,
  "decoded": true,
  "qr_text": "milliTeknoloji",
  "confidence": 0.97,
  "latency_ms": 11.2,
  "bbox_uv": [0.46, 0.44, 0.54, 0.52]
}
```

---

## 3. Veri Seti Bölme Kuralları (Veri Sızıntısını Önleme — Görev Belgesi §7)

1. **Sahne / Uçuş Bazlı Bölme:** Aynı uçuş koşusunun ardışık kareleri asla hem `train` hem `val/test` içine dağıtılmamalıdır; bölme **oturum (session) veya senaryo/seed bazında** yapılmalıdır.
2. **Sentetik vs Gerçek Ayrımı:** Sentetik UE5 verisi ile gerçek saha uçuş videoları ayrı etiketlenmeli; nihai doğruluk metrikleri (`mAP`, `precision`, `recall`, `FPS`) **görülmemiş gerçek test videoları** üzerinde ayrıca raporlanmalıdır.
3. **Küçük Hedef & Zorlu Koşul Dengesi:** Uzak hedef (`<%5`–`%6`), ters ışık, rüzgâr/yatış açıları, kısmi örtülme (45° QR duvarı) örnekleri ayrı test dilimi olarak tutulmalıdır.
