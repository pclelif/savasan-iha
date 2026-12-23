# Talon 1400 — Simülasyon Veri ve Varsayım Doğrulama Listesi

Bu liste, Unreal Engine + JSBSim simülasyonuna şu ana kadar girilen tüm uçak, itki, aerodinamik ve kamera verilerini içerir. Ekipten daha önce paylaşılan teknik veriler ve bench tablosu **3. bölümde (Kesinleşmiş)** yer alır; **1. ve 2. bölümdeki** eksik/varsayımsal değerlerin gerçek uçak / CAD / XFLR5 verilerine göre teyit edilmesi veya güncellenmesi gerekmektedir.

---

## 1. Varsayım Olarak Girilen Değerler (`[ASSUMPTION]`) — Öncelikli Teyit Gerekiyor

### 1.1 Kütle, Ağırlık Merkezi (CG) ve Atalet

| Parametre | Şu Anki Değer | Not / Beklenen Veri |
|---|---|---|
| Boş kütle (gövde + aviyonik + motor + servolar) | `1350 g` | Gerçek kütle kırılımı (motor `143 g` kesin) |
| Batarya modeli ve kütlesi | `850 g` (`Leopard Power 10000 mAh 4S 14.8V 25C LiPo`) | Güncel `4S` pil modeli ve ağırlığı (`Ek 3.1.1`'e göre ön bölmede) |
| Batarya konumu (burun ucundan) | `x = 243 mm`, `z = -10 mm` | Pilin gövdedeki ölçümü |
| Kanat hücum kenarı (burun ucundan) | `270 mm` (`CG = 270 + 63 = 333 mm`) | Burun ucu → kanat hücum kenarı CAD ölçüsü |
| Atalet momentleri (`Ixx`, `Iyy`, `Izz`, `Ixz`) | `0.085`, `0.068`, `0.138`, `0.004 kg·m²` | SolidWorks / CAD atalet çıktısı |

### 1.2 İtki Dinamikleri ve ESC

| Parametre | Şu Anki Değer | Not / Beklenen Veri |
|---|---|---|
| Motor + ESC mekanik verimi / şaft gücü | `%82` → `770 W` şaft (`935.36 W` elektrik üzerinden) | Motor KV ve verim bilgisi varsa |
| Dinamik itki eğrisi (sıfır itki ilerleme oranı) | `J0 = 0.68` (`APC 13×6.5E` türetilmiş) | Dinamik itki / uçuş verisi varsa |
| Pervane + rotor dönme ataleti | `0.00085 slug·ft²` (`~0.4 s` devirlenme) | Yaklaşık tahmin |
| ESC gaz tepki gecikmesi ve gaz % eğrisi | `c1 = 20` (`~0.05 s`), bench tablosunda gaz % sütunu yok | Bench testinde gaz % / PWM karşılıkları varsa |

### 1.3 Aerodinamik ve Kuyruk (`Eppler E205` + `V-Tail`)

| Parametre | Şu Anki Değer | Not / Beklenen Veri |
|---|---|---|
| Kanat montaj açısı (`wing_incidence`) | `+2.0°` | Kanadın gövdeye oturma açısı (`0°` mi, `+2°` mi?) |
| V-Tail projeksiyon alanları | Yatay `4.65 dm²`, dikey `2.97 dm²` | Gerçek V-Tail alanı ve dihedral açısı |
| Kuyruk kolu (CG → kuyruk aerodinamik merkezi) | `470 mm` | CAD ölçüsü |
| Sıfır hücum açısı taşıma (`CL0`) | `0.33` (`α = 0°`) | XFLR5 / AVL / CFD çıktısı |
| Parazit sürükleme (`CD0`) ve Oswald verimi (`e`) | `CD0 = 0.036`, `e = 0.80` (`k = 0.0632`) | XFLR5 / AVL / CFD çıktısı |
| Pitch stabilitesi ve kontrolü | `Cm0 = +0.015`, `Cm_alpha = -0.52` (`~%11` statik marj), `Cm_de = -0.88`, `Cm_q = -12.5` | XFLR5 stabilite analizi |
| Roll / Yaw türevleri | `Cl_da = 0.19`, `Cl_p = -0.46`, `Cl_beta = -0.065`, `Cn_beta = 0.085`, `Cn_dr = -0.075` | XFLR5 stabilite analizi |

### 1.4 Kontrol Yüzeyleri ve Kalkış (Catapult / Elden Atış)

| Parametre | Şu Anki Değer | Not / Beklenen Veri |
|---|---|---|
| Aileron ve V-Tail maksimum sapma açısı | `±15°` | Gerçek mekanik limit (`±15°`, `±20°`, `±25°`?) |
| Servo hızı ve gecikmesi | Anlık (gecikme modellenmedi) | Kullanılan servo modeli / hızı |
| Kalkış açısı | `+12°` pitch *(yükseklik `2.0 m` kesinleşti)* | Gerçek elden atış / katapult açısı |
| Kalkış itkisi ve çıkış hızı | `0.28 s` itki, `~5.6–6.4 G`, çıkış hızı `15.6 m/s (56 km/h)` | Gerçek atış / katapult hızı |

### 1.5 Burun Kamerası (`IMX477`) — Geçici Onayla Girilenler

| Parametre | Şu Anki Değer | Durum |
|---|---|---|
| Montaj konumu (gövde merkezine göre) | `(42.83, 0, 0) cm` (burun ucunun `0.5 cm` önü) | Fiziksel cetvel ölçümü gelince güncellenecek |
| Montaj açısı | `Roll = 0°`, `Pitch = -10°`, `Yaw = 0°` | Şematik geçici değer kullanılıyor; fiziksel ölçümle güncellenecek |
| İç kalibrasyon (`K`) ve distorsiyon | Sentetik `K` (`fx = fy = 1218.55 px`), parametrik `%15.5` (`< %16`), odak `3.0 m` | Analitik değer; fiziksel satranç tahtası kalibrasyonu sonrası güncellenecek |

---

## 2. Teyit Bekleyen / Ufak Tutarsızlık İçeren Değerler (`[NEEDS VERIFICATION]`)

| Parametre | Şu Anki Değer | Not |
|---|---|---|
| Toplam kalkış ağırlığı (AUW) | `2200 g` | Önceki gövde `3228 g` idi; güncel hedef kesin `2200 g` mı? |
| Açıklık oranı (`AR`) | `6.3` | Geometrik hesap `b² / S = 1.305² / 0.275 = 6.193` çıkıyor |
| `CLmax` ve stall açısı / hızı | `CLmax ≈ 1.20`, stall `≈ 15°`, `Vs ≈ 11.1 m/s (40 km/h)` | `2200 g` ve `CLmax = 1.20` ile teorik stall `10.33 m/s` çıkıyor |
| Referans seyir ve dalış hızı | Seyir `18.2 m/s (65.5 km/h)`, dalış `25–30 m/s (90–108 km/h)` | Güncel uçuş zarfı teyidi |
| Hedef manevra yük faktörü | `1.93 G` | Tasarım / yapısal limit teyidi |

---

## 3. Kesinleşmiş / Ekipten Doğrulanmış Veriler (Referans)

| Parametre | Değer |
|---|---|
| Kanat açıklığı (`Wingspan`) | `1305 mm` |
| Kanat alanı (`Wing Area`) | `27.5 dm²` (`0.275 m²`) |
| Gövde uzunluğu / arka yükseklik (`Ek 3.1.1`) | `830 mm` / `148 mm` |
| Kök veter (`Root Chord`) / `MAC` | `240 mm` / `211 mm` |
| Ağırlık merkezi (`CG`) | Kanat hücum kenarından `63 mm` geride (`~%29.9 MAC`) |
| Kanat profili (`Airfoil`) | `Eppler E205` |
| Konfigürasyon ve kalkış | `V-Tail`, arkadan itici (pusher), katapult / elden atış (`2.0 m` çıkış yüksekliği) |
| Optimal seyir hızı / kanat yüklemesi | `55–65 km/h` (`15.3–18.1 m/s`) / `54–120 g/dm²` (`2200 g`'da `80 g/dm²`) |
| Motor + pervane + bench testi (`4S 14.8V`) | `143 g` motor + `APC 13×6.5`, maks. `3350 gf @ 9230 RPM`, `63.2 A`, `935.36 W` (`3.58 g/W`) |
| Görev kamerası (`Sony IMX477`) | `4056 × 3040` (`12.3 MP`), sensör `6.2868 × 4.712 mm` (diyagonal `7.86 mm`), piksel `1.55 µm`, BFL `3.25 mm`, `f/2.2` *(ikincil spec: `f/2.7`)*, FOV `118°` yatay / `87°` dikey / `160°` diyagonal *(ikincil spec: `117.6° / 85.6° / 154.2°`)*, distorsiyon `< %16` |
