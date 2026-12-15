# HSS (Dinamik Yasaklı Bölgeler) & Emniyet / Failsafe Simülasyonu (`L_FailsafeTest`)

Bu modül, TEKNOFEST 2026 şartname senaryolarını ve SAS Aerospace KTR tasarımını incelemek için hazırlanmış bir simülasyon ortamıdır. Headless/live runner JSBSim 6-DoF kullanır; uçak parametreleri henüz uçuş testleriyle doğrulanmadığından sonuçlar sertifikalı gerçek uçuş performansı olarak yorumlanmamalıdır.

---

## 1. Kapsam ve Doğruluk Sınırları (Anti-Faking Beyanı)

- **Uçuş Fiziği (`JSBSim 6-DoF`):** `Sim/hss_failsafe_runner.py` JSBSim `talon1400.xml` modeliyle `200 Hz` sabit adımda çalışır (`UDP 5505` + `UDP 5511`). Uçağın aerodinamik/atalet parametreleri ölçülüp doğrulanana kadar model araştırma prototipidir.
- **Mock Yarışma Sunucusu (`source="mock_competition_server"`):** HSS merkez koordinatları `(N, E)`, yarıçapları `R` ve `INACTIVE → PRE_WARNING → ACTIVE → INACTIVE` durum geçişleri görev belgesinde belirtildiği gibi açıkça etiketli mock sunucu verisidir.
- **Dahili PIE Önizlemesi (`KINEMATIC PREVIEW`):** JSBSim başlatılamazsa çalışan basitleştirilmiş kinematik yedektir; uçuş fiziği kanıtı değildir. PIE başlangıcında JSBSim otomatik başlatılır ve HUD `JSBSIM 6-DoF` bağlantısı gelene kadar önizlemeyi açıkça etiketler. Paneldeki JSBSim düğmesi süreci durdurup yeniden başlatır.

---

## 2. Modellenen Kurallar ve Algoritmalar

### 2.1 HSS — Hava Savunma Sistemi Kaçınma (`Şartname §6.3` & `KTR §5`)
- **Sanal Bölgeler:** Mantıksal ihlal kontrolü irtifadan bağımsız dairesel alan kullanır. 3B görselleştirme kapaksız Fresnel kenar vurgusu, belirgin zemin izdüşüm halkası, ince `100 m` uçuş irtifası halkası ve pasif bölgelerde yalnızca gri zemin halkası kullanır; bölge üstü cam etiketler (`HSS-1 · R55m · ACTIVE`), zemin merkez `+` işaretçisi ve 2B YKİ mini-haritası ile sahne görüşü bozulmadan okunaklı kalır.
- **KTR §5 Yerel Kaçınma Güdümü (`Sim/hss_engine.py`):**
  - Yatay mesafe $d = \sqrt{(x - x_z)^2 + (y - y_z)^2}$ ve güvenlik boşluğu $m = d - R_z$ sürekli izlenir.
  - Yaklaşma hızı ve Talon 1400 dönüş yarıçapı ($R_{\text{turn}} \approx 48\text{ m}$) dikkate alınarak dışa itici + tutarlı teğetsel yönlendirme ($\vec{v}_{\text{new}} = \vec{v}_{\text{nom}} + k_r \hat{u}_{\text{out}} + k_t \hat{u}_{\text{tan}}$) ile koordineli yatışlı dönüş uygulanır.
- **Hakem Ceza Kuralı (`Tablo 4`):** Aktif kırmızı bölgede geçirilen her tam saniye için `-5 puan`; toplam ihlal `> 30 sn` olursa zorunlu iniş (`hss_forced_landing = True`).

### 2.2 Emniyet / Failsafe Senaryoları (`Şartname §7.2.2, §9` & `KTR §9.4`)

| # | Senaryo (`--scenario`) | Tetikleyici | Beklenen Davranış & Doğrulama Ölçütü |
|---|---|---|---|
| 1 | `hss_dynamic_avoidance` | Rota üzerinde dinamik açılan 3 HSS/Jamming bölgesi (`2 m/s` yan rüzgâr) | `0.00 s` HSS ihlali, `0` geofence ihlali, `0` ceza puanı |
| 2 | `hss_corridor_transit` | 2 aktif HSS bölgesi arasında oluşan dar hava koridoru | Koridordan güvenli geçiş, `0.00 s` HSS ihlali |
| 3 | `failsafe_server_telemetry_loss` | Yarışma sunucusuna telemetri kaybı | Hakem telemetri sayacı/ihraç olayı; bu kanal uçağın kontrol bağlantısı gibi RTL başlatmaz |
| 4 | `failsafe_control_link_rtl` | Otonom uçakta kontrol/veri bağı kaybı `10 s` | RTL güdümü; Home yarıçapı çevresinde en az `10 s` kararlı yörünge şartı |
| 5 | `failsafe_rc_terminate` | Manuel modda RC kaybı `10 s` (Şartname §9) | Gaz `0`, elevator `-1`, rudder `-1`, aileron `+1` komutlarının uygulandığı doğrulanır. Fiziksel zemin çarpışması/iniş modellenmez. |
| 6 | `failsafe_geofence` | Arena sınırına/irtifa tabanına hatalı komut (`4 m/s` rüzgâr) | Kurtarma güdümü ve yarışma diskalifiye sayacı ölçülür; kısa sınır ihlalleri raporda ayrıca görünür. |
| 7 | `failsafe_false_det_watchdog` | Sentetik tespitler + hedef kaybı + sim zamanı durdurma | Süreklilik filtresi ve sim zamanı watchdog'u sınanır; gerçek görüntü dedektörü veya süreç kilitlenmesi testi değildir. |

---

## 3. Port Tablosu (`L_FailsafeTest`)

| Port | Protokol | Yön | İçerik |
|---|---|---|---|
| `5505` | UDP | Python JSBSim → UE5 (`ATalonFlightBridgeActor`) | Ownship 6-DoF konum, yönelim, hız, kontrol yüzeyleri, RPM |
| `5511` | UDP | Python HSS Runner → UE5 (`ATalonHssFailsafeManager`) | Mock HSS bölgeleri, Failsafe durumu, ihlal ve ceza sayaçları |

---

## 4. Çalıştırma Komutları

### Unreal Editor (`L_FailsafeTest`)
1. `/Game/Talon1400/L_FailsafeTest` sahnesini açıp **Play (PIE)** basın. JSBSim varsayılan olarak başlatılır; HUD'da `JSBSIM 6-DoF` görünmesini bekleyin. `KINEMATIC PREVIEW` görünüyorsa gerçek fizik süreci/UDP bağlantısı başlamamıştır.
2. Kısayollar:
   - **`C`**: Kamera değiştir (`Chase Cam` → `Tactical Overview` → `IMX477 Nose`)
   - **`1`–`6`**: Senaryo seçimi (`Dynamic HSS`, `HSS Corridor`, `Control Link -> RTL`, `RC -> Terminate`, `Geofence Test`, `Det / Watchdog`)
   - **`SPACE`**: Duraklat / Devam | **`R`**: Sıfırla | **`F`**: 3B uçuş izleri | **`H`**: HUD aç/kapat
3. Senaryo değiştirdikten sonra runner otomatik yeniden başlatılır; panel düğmesi JSBSim sürecini durdurup başlatır.

### Terminal (Canlı UE5 veya Headless Doğrulama + KTR §8.3 Grafik)
```zsh
# Canlı UE5 — Dinamik 3 HSS bölgesinden 6-DoF kaçınma
./Sim/run_hss_failsafe.sh --scenario hss_dynamic_avoidance --wind-mps 2.0

# Canlı UE5 — Uçak kontrol bağı kopması -> HSS'ten kaçınarak otonom RTL
./Sim/run_hss_failsafe.sh --scenario failsafe_control_link_rtl

# Canlı UE5 — Manuel RC kopması -> Uçuş Sonlandırma (Terminate)
./Sim/run_hss_failsafe.sh --scenario failsafe_rc_terminate

# Headless 6-DoF senaryolarını çalıştır ve KTR 8.3 grafiklerini üret
Sim/.venv/bin/python Sim/test_hss_failsafe.py

# Son koşunun 6 panelli KTR 8.3 rapor grafiğini üret
Sim/.venv/bin/python Sim/tools/analyze_hss_log.py --latest
```

---

## 5. Kanıtın Sınırları

Headless testler Python/JSBSim senaryolarını doğrular; Unreal C++ derlemesini, PIE çizimini, gerçek UDP paket kaybını, görüntü dedektörünü veya uçuşa uygunluğu tek başına doğrulamaz. Test raporları ölçülen ihlal, ceza, yörünge tutma süresi ve komutları ayrı ayrı gösterir. Eski rapor dosyaları yeni test kodunun kanıtı sayılmamalıdır.
