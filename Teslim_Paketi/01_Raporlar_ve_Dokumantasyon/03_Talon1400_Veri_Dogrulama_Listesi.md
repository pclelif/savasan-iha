# talon 1400 — simülasyon veri ve varsayım doğrulama listesi

bu liste, unreal engine + jsbsim simülasyonuna şu ana kadar girilen tüm uçak, itki, aerodinamik ve kamera verilerini içerir.
ekipten daha önce paylaşılan teknik veriler ve bench tablosu **3. bölümde (kesinleşmiş)** yer alır; **1. ve 2. bölümdeki** eksik/varsayımsal değerlerin gerçek uçak / cad / xflr5 verilerine göre teyit edilmesi veya güncellenmesi gerekiyor.

---

## 1. varsayım olarak girilen değerler (`assumption`) — öncelikli teyit gerekiyor

### 1.1 kütle, ağırlık merkezi (cg) ve atalet

| parametre | şu anki değer | not / beklenen veri |
|---|---|---|
| boş kütle (gövde + aviyonik + motor + servolar) | `1350 g` | gerçek kütle kırılımı (motor `143 g` kesin) |
| batarya modeli ve kütlesi | `850 g` (`leopard power 10000 mah 4s 14.8v 25c lipo`) | güncel `4s` pil modeli ve ağırlığı (`ek 3.1.1`'e göre ön bölmede) |
| batarya konumu (burun ucundan) | `x = 243 mm`, `z = -10 mm` | pilin gövdedeki ölçümü |
| kanat hücum kenarı (burun ucundan) | `270 mm` (cg = `270 + 63 = 333 mm`) | burun ucu → kanat hücum kenarı cad ölçüsü |
| atalet momentleri (`Ixx`, `Iyy`, `Izz`, `Ixz`) | `0.085`, `0.068`, `0.138`, `0.004 kg·m²` | solidworks / cad atalet çıktısı |

### 1.2 itki dinamikleri ve esc

| parametre | şu anki değer | not / beklenen veri |
|---|---|---|
| motor + esc mekanik verimi / şaft gücü | `%82` → `770 w` şaft (`935.36 w` elektrik üzerinden) | motor kv ve verim bilgisi varsa |
| dinamik itki eğrisi (sıfır itki ilerleme oranı) | `J0 = 0.68` (`apc 13x6.5e` türetilmiş) | dinamik itki / uçuş verisi varsa |
| pervane + rotor dönme ataleti | `0.00085 slug·ft²` (~`0.4 s` devirlenme) | yaklaşık tahmin |
| esc gaz tepki gecikmesi & gaz % eğrisi | `c1 = 20` (~`0.05 s`), bench tablosunda gaz % sütunu yok | bench testinde gaz % / pwm karşılıkları varsa |

### 1.3 aerodinamik ve kuyruk (`eppler e205` + `v-tail`)

| parametre | şu anki değer | not / beklenen veri |
|---|---|---|
| kanat montaj açısı (`wing_incidence`) | `+2.0°` | kanadın gövdeye oturma açısı (`0°` mi, `+2°` mi?) |
| v-tail projeksiyon alanları | yatay `4.65 dm²`, dikey `2.97 dm²` | gerçek v-tail alanı ve dihedral açısı |
| kuyruk kolu (cg → kuyruk aerodinamik merkezi) | `470 mm` | cad ölçüsü |
| sıfır hücum açısı taşıma (`CL0`) | `0.33` (`α = 0°`) | xflr5 / avl / cfd çıktısı |
| parazit sürükleme (`CD0`) ve oswald verimi (`e`) | `CD0 = 0.036`, `e = 0.80` (`k = 0.0632`) | xflr5 / avl / cfd çıktısı |
| pitch stabilitesi ve kontrolü | `Cm0 = +0.015`, `Cm_alpha = -0.52` (~`%11` statik marj), `Cm_de = -0.88`, `Cm_q = -12.5` | xflr5 stabilite analizi |
| roll / yaw türevleri | `Cl_da = 0.19`, `Cl_p = -0.46`, `Cl_beta = -0.065`, `Cn_beta = 0.085`, `Cn_dr = -0.075` | xflr5 stabilite analizi |

### 1.4 kontrol yüzeyleri ve kalkış (catapult / elden atış)

| parametre | şu anki değer | not / beklenen veri |
|---|---|---|
| aileron ve v-tail maksimum sapma açısı | `±15°` | gerçek mekanik limit (`±15°`, `±20°`, `±25°`?) |
| servo hızı ve gecikmesi | anlık (gecikme modellenmedi) | kullanılan servo modeli / hızı |
| kalkış açısı | `+12°` pitch *(yükseklik `2.0 m` kesinleşti)* | gerçek elden atış / katapult açısı |
| kalkış itkisi ve çıkış hızı | `0.28 s` itki, `~5.6–6.4 g`, çıkış hızı `15.6 m/s (56 km/h)` | gerçek atış / katapult hızı |

### 1.5 burun kamerası (`imx477`) — ekip geçici onayıyla girilenler

| parametre | şu anki değer | durum |
|---|---|---|
| montaj konumu (gövde merkezine göre) | `(42.83, 0, 0) cm` (burun ucunun `0.5 cm` önü) | fiziksel cetvel ölçümü gelince güncellenecek |
| montaj açısı | `roll = 0°`, `pitch = -10°`, `yaw = 0°` | şematik geçici değer kullanılıyor; fiziksel ölçüm gelince güncellenecek |
| iç kalibrasyon (`K`) ve distorsiyon | sentetik `K` (`fx=fy=1218.55 px`), parametrik `%15.5` (`< %16`), odak `3.0 m` | şimdilik analitik değer kullanılıyor; ileride kalibrasyon yapılırsa güncellenecek |

---

## 2. ufak tutarsızlık / teyit bekleyen değerler (`needs verification`)

| parametre | şu anki değer | not |
|---|---|---|
| toplam kalkış ağırlığı (auw) | `2200 g` | önceki gövde `3228 g` idi; güncel hedef kesin `2200 g` mı? |
| aspect ratio (`ar`) | `6.3` | geometrik hesap `b² / S = 1.305² / 0.275 = 6.193` çıkıyor |
| `CLmax` ve stall açısı / hızı | `CLmax ≈ 1.20`, stall `≈ 15°`, `Vs ≈ 11.1 m/s (40 km/h)` | `2200 g` ve `CLmax=1.20` ile teorik stall `10.33 m/s` çıkıyor |
| referans seyir ve dalış hızı | seyir `18.2 m/s (65.5 km/h)`, dalış `25–30 m/s (90–108 km/h)` | güncel uçuş zarfı teyidi |
| hedef manevra yük faktörü | `1.93 g` | tasarım / yapısal limit teyidi |

---

## 3. kesinleşmiş / ekipten doğrulanmış veriler (referans)

| parametre | değer |
|---|---|
| kanat açıklığı (`wingspan`) | `1305 mm` |
| kanat alanı (`wing area`) | `27.5 dm²` (`0.275 m²`) |
| gövde uzunluğu / arka yükseklik (`ek 3.1.1`) | `830 mm` / `148 mm` |
| kök veter (`root chord`) / `mac` | `240 mm` / `211 mm` |
| ağırlık merkezi (`cg`) | kanat hücum kenarından `63 mm` geride (`~%29.9 mac`) |
| kanat profili (`airfoil`) | `eppler e205` |
| konfigürasyon ve kalkış | `v-tail`, arkadan itici (pusher), katapult / elden atış (`2.0 m` çıkış yüksekliği) |
| optimal seyir hızı / kanat yüklemesi | `55–65 km/h` (`15.3–18.1 m/s`) / `54–120 g/dm²` (`2200 g`'da `80 g/dm²`) |
| motor + pervane + bench testi (`4s 14.8v`) | `143 g` motor + `apc 13x6.5`, max `3350 gf @ 9230 rpm`, `63.2 a`, `935.36 w` (`3.58 g/w`) |
| görev kamerası (`sony imx477`) | `4056 × 3040` (`12.3 mp`), sensör `6.2868 × 4.712 mm` (diyagonal `7.86 mm`), piksel `1.55 µm`, bfl `3.25 mm`, `f/2.2` *(ikincil spec: `f/2.7`)*, fov `118°` yatay / `87°` dikey / `160°` diyagonal *(ikincil spec: `117.6° / 85.6° / 154.2°`)*, distorsiyon `< %16` |
