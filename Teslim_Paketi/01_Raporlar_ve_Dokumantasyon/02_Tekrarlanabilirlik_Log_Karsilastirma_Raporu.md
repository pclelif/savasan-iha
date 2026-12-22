# Tekrarlanabilirlik (Determinizm) Log Karşılaştırma Raporu

**Görev Belgesi Karşılığı:** §3D (Test ve ölçüm altyapısı) & §6 (*"En az bir senaryoyu aynı başlangıç koşullarıyla tekrar çalıştır ve log farklarını karşılaştır."*)

---

## 1. Test Protokolü ve Başlangıç Koşulları

| Parametre | Değer |
|---|---|
| **Senaryo** | `dual_rival_swap` (Çift rakip: Kırmızı Rakip 1 → Mavi Rakip 2 geçişli otonom kilitlenme) |
| **Fizik Motoru** | Multi-JSBSim 6-DoF (`talon1400.xml`, sabit adım `dt = 0.005 s` / `200 Hz`) |
| **Süre & Örnekleme** | `75.0 s` görev süresi, `25 Hz` görev/hakem kaydı (`1875` zaman adımı) |
| **Rastgele Seed** | `seed = 42` (her iki koşuda birebir aynı) |
| **Çevre Koşulu** | `2.0 m/s` Doğu yönlü sürekli yan rüzgâr |
| **Beklenen Sonuç** | Rakip 1 ve Rakip 2 üzerinde toplam `≥ 2` geçerli `4.0 s` otonom kilitlenme, `0` hatalı kilit cezası, koşular arası sıfıra yakın fark |

---

## 2. Koşu 1 vs Koşu 2 Sonuç Özeti

| Metrik | Koşu 1 (`tekrarlanabilirlik_kosu_1.csv`) | Koşu 2 (`tekrarlanabilirlik_kosu_2.csv`) | Mutlak Fark |
|---|---|---|---|
| **Satır Sayısı (25 Hz)** | `1875` | `1875` | `0` |
| **Rakip 1 Kilit Zamanı** | `t = 10.72 s` (`VALID_AUTONOMOUS_LOCK`) | `t = 10.72 s` (`VALID_AUTONOMOUS_LOCK`) | `0.00 s` |
| **Rakip 2 Kilit Zamanı** | `t = 49.56 s` (`VALID_AUTONOMOUS_LOCK`) | `t = 49.56 s` (`VALID_AUTONOMOUS_LOCK`) | `0.00 s` |
| **Geçerli Otonom Kilit / Ceza** | `2 / 0` | `2 / 0` | `0 / 0` |
| **Şartname Puanı** | `1000 pts` | `1000 pts` | `0 pts` |
| **Ortalama `|ex|` / `|ey|`** | `0.218 / 0.113` | `0.218 / 0.113` | `0.000` |
| **G-Yükü Bandı (`Nz`)** | `0.85 G .. 1.47 G` | `0.85 G .. 1.47 G` | `0.00 G` |

---

## 3. Kanal Bazlı Maksimum & RMS Log Farkları (`1875` Örnek)

| Telemetri Kanalı | Maksimum Mutlak Fark (`max |Δ|`) | RMS Farkı (`RMS`) | Durum |
|---|---|---|---|
| Kuzey Konumu (`own_n`, m) | `0.000000 m` | `0.000000 m` | Birebir eşleşti |
| Doğu Konumu (`own_e`, m) | `0.000000 m` | `0.000000 m` | Birebir eşleşti |
| İrtifa (`own_alt`, m) | `0.000000 m` | `0.000000 m` | Birebir eşleşti |
| Hava Hızı (`own_ias_kmh`, km/h) | `0.000000 km/h` | `0.000000 km/h` | Birebir eşleşti |
| Yatış Açısı (`own_roll`, °) | `0.000000°` | `0.000000°` | Birebir eşleşti |
| Yunuslama Açısı (`own_pitch`, °) | `0.000000°` | `0.000000°` | Birebir eşleşti |
| Yön Açısı (`own_yaw`, °) | `0.000000°` | `0.000000°` | Birebir eşleşti |
| G-Yükü (`own_nz`, G) | `0.000000 G` | `0.000000 G` | Birebir eşleşti |
| Yatay Merkezleme Hatası (`det_ex`) | `0.000000` | `0.000000` | Birebir eşleşti |
| Dikey Merkezleme Hatası (`det_ey`) | `0.000000` | `0.000000` | Birebir eşleşti |
| Kilit Sayacı (`lock_sec`, s) | `0.000000 s` | `0.000000 s` | Birebir eşleşti |

---

## 4. İlgili Kanıt Dosyaları

- **Karşılaştırma Grafiği:** `../02_KTR_Grafikleri/11_Tekrarlanabilirlik_Kosu1_vs_Kosu2_Fark_Grafigi.png`
- **Koşu 1 Ham Logu:** `../03_Telemetri_ve_Test_Loglari/02_Kilitlenme_Gorevi/tekrarlanabilirlik_kosu_1.csv`
- **Koşu 2 Ham Logu:** `../03_Telemetri_ve_Test_Loglari/02_Kilitlenme_Gorevi/tekrarlanabilirlik_kosu_2.csv`

**Sonuç:** 200 Hz sabit adımlı JSBSim + deterministik `seed` yapısı sayesinde aynı başlangıç koşuluyla yapılan tekrarlı simülasyon koşuları bit düzeyinde birebir tekrarlanabilirdir; bu sayede kontrolcü/AI algoritması değişikliklerinin etkisi güvenle A/B test edilebilir.
