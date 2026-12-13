# İğne — test plağı ölçüm eklentisi

İğne, pikap ayarı için canlı ölçüm yapan bir ses eklentisi (VST3/AU). Phono girişinin olduğu kanala efekt olarak konur ve sesi değiştirmeden geçirir. Test plağında hangi parçanın çaldığını kendisi tanır ve ölçümleri o anda gösterir. Ortofon Test Record'a göre hazırlandı; aynı tür sinyalleri (1 kHz tek kanal tonları, 315 Hz yanal tonlar, logaritmik frekans taramaları) içeren başka test plaklarıyla da çalışır.

## Kurulum (Mac)

1. GitHub'da **Actions** sekmesine gir. En son yeşil (✓) çalışmayı aç, en alttaki `Igne-mac-…` paketini indir ve aç.
2. Dosyaları kopyala:
   - `Igne.vst3` → `~/Library/Audio/Plug-Ins/VST3/`
   - `Igne.component` → `~/Library/Audio/Plug-Ins/Components/`
3. Eklenti imzasız olduğu için macOS ilk açılışta onu engelleyebilir. Terminal'de şu komutu bir kez çalıştır:
   ```
   xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Igne.vst3 ~/Library/Audio/Plug-Ins/Components/Igne.component
   ```
4. Ableton > Preferences > Plug-Ins bölümünde **Use VST3 Plug-in System Folders** ve **Use Audio Units** açık olsun, sonra **Rescan**.

Paket hem Apple Silicon hem Intel/Rosetta için derlenir.

**Windows:** `Igne-windows` paketindeki `Igne.vst3` klasörünü `C:\Program Files\Common Files\VST3\` içine kopyala.

## Ableton'da hazırlık

1. Phono preamp çıkışını ses kartının stereo girişine bağla.
2. Bir audio kanal aç, girişini o stereo girişe ayarla, **Monitor**'u **In** yap.
3. Kanala **Igne**'yi efekt olarak ekle. Önüne başka efekt koyma.
4. Kazancı, en yüksek parçalarda (100 µm izleme tonu ya da genlik taramasının sonu) sağ üstteki göstergeler kırmızıya dönmeyecek şekilde ayarla. Yaklaşık −6 dBFS tepe yeterli. Sinyal tam ölçeğe ulaşırsa üstte kırmızı **KIRPILMA** uyarısı çıkar ve o anki ölçüm kaydedilmez: kırpılmış sinyalde THD ve harmonik değerleri anlamsızdır.
5. 96 kHz örnekleme hızı önerilir: frekans taraması yaklaşık 45 kHz'e kadar ölçülür. 44,1 ya da 48 kHz'te 20 kHz'e kadar ölçülür.

## Kullanım

Üstteki **Plak** düğmesiyle kullandığın test plağını seç: *Ortofon Test Record* ya da *Ultimate Analogue Test LP* (Analogue Productions). Seçim yalnızca parça numaralarını ve yönergeleri değiştirir; sinyaller her iki plakta da kendiliğinden tanınır.

Sağ üstte, o an çalan sinyalin ne olarak tanındığı yazar: *1 kHz referans tonu · sol kanal*, *315 Hz izleme testi*, *Frekans taraması · sağ kanal · 4,3 kHz* ya da *Sinyal yok*.

### Canlı · 1 kHz tonları (5–8. parçalar)
Her kanal tonu için, parça çaldığı sürece biriken **ortalama** gösterilir. 2. harmoniğin altında ölçülen en düşük ve en yüksek değer (*aralık*), sızıntının altında da standart sapması (*±*) yazar. Değerler plak her döndüğünde biraz dalgalanır; ortalama bu dalgalanmayı giderir.

Bir kanalın tonu yeniden başladığında (2,5 saniyeden uzun sessizlik ya da araya diğer kanalın tonu girerse) yeni bir ortalama başlar. Üstteki satır hangi parçanın ölçüldüğünü gösterir: son kayıttan beri sol kanalın ilk tonu *5. parça*, ikincisi *7. parça* sayılır (sağda 6 ve 8). Eklenti 5 ile 7'yi sinyalden ayırt edemez; bu, parçaları sırayla çaldığın varsayımına dayanır. **Ortalamayı sıfırla** düğmesi baştan başlatır.

Ölçülen büyüklükler:
- **Karşı kanala sızıntı** (dB) ve **fazı**: azimut göstergesi. Hedef, iki yöndeki sızıntının birbirine eşit ve olabildiğince düşük olması. Fazlar zıtsa (biri 0°, öteki 180° civarı) sızıntının ana nedeni kafanın yana yatıklığıdır ve azimutla düzelir. Fazlar aynı yöndeyse sızıntının büyük kısmı kafanın kendisinden gelir.
- **2. harmonik** (%): VTA göstergesi. Tek kanallı kesimde dikey bileşen vardır ve dikey açı hatası esas olarak 2. harmonik üretir.
- **Hız** ve **wow & flutter**: ton en az 4 saniye çaldığında hesaplanır. Wow & flutter ağırlıksız (unweighted) RMS'tir; üreticilerin verdiği ağırlıklı değerler genelde daha düşüktür. "En büyük bileşen" 0,56 Hz civarındaysa sapma devir başına bir kez tekrarlanıyordur; bu çoğunlukla plağın deliğinin tam merkezde olmamasından gelir.

### Geçmiş
Son iki dakikanın grafiği. **VTA · H2** ya da **Azimut · sızıntı** seçilir. 1 kHz parçası çalarken kuleyi ya da azimutu yavaşça çevirip değerin nasıl değiştiğini izleyebilirsin.

### Seri
Ayarı adım adım ölçmek için:
1. **VTA** ya da **Azimut** seç.
2. Kuleyi bir değere getir, 5. ve 6. parçaları baştan sona çal.
3. Kutuya ayar değerini yaz (örneğin kule için 4,2) ve **Noktayı kaydet**'e bas. Kaydedilen değer, son kayıttan beri **her kanalın ilk tonunun ortalamasıdır** (yani 5. ve 6. parça). Ortalamaya en az yaklaşık 3 saniyelik ölçüm girmesi gerekir. Kayıttan sonra ortalamalar sıfırlanır; bir sonraki ayar için tonları yeniden çal.
4. 3–5 farklı ayarda tekrarla, her seferinde aynı parçalarla. Grafikteki dikey çizgiler her noktanın ± dağılımını gösterir; iki nokta arasındaki fark bu çizgilerden küçükse aradaki fark ölçüm gürültüsü içinde kalıyor demektir, adımı büyüt. Araç noktalara bir parabol uydurur ve en iyi değeri gösterir: VTA için en düşük ortalama 2. harmonik, azimut için en düşük ortalama sızıntı.

Ortofon Test Record'da intermodülasyon (IMD) parçası yok; VTA serisi bu yüzden 2. harmoniğe dayanır. Seride belirgin bir minimum çıkmazsa, plak VTA'ya yeterince duyarlı değildir; son kararı kulakla ver.

### VTA için dikey ölçümler (Ultimate Analogue Test LP)
Bu plakta VTA'ya Ortofon'daki tek kanallı tonlardan çok daha duyarlı iki parça var. İkisi de çalındığında Canlı panel kendi görünümüne geçer:
- **IMD (1. yüz 9. parça, 60 Hz + 4 kHz, 4:1):** 4 kHz tonunun çevresindeki 4 kHz ± 60/120/180 Hz yan bantlarının toplam genliği, 4 kHz genliğine oranlanır. Eklenti sinyalin dikey mi yanal mı kesildiğini de kendisi bulur ve altta yazar.
- **Dikey 1 kHz (2. yüz 4. parça):** Kanallar ters fazlıdır; hareketin tamamı dikeydir. 2. harmonik doğrudan VTA hatasını gösterir.

Seri panelinde VTA seçiliyken **Ölçüt** düğmesi hangi değerin çizileceğini seçer: *IMD*, *H2 dikey* ya da *H2 tek kanal*. Bir noktayı kaydettiğinde o ayarda çalınan bütün ölçümler birlikte saklanır; ölçütü sonradan değiştirebilirsin. Her ayarda aynı parçaları çal.

Hız ve wow & flutter, 1. yüz 10. parçadaki 3150 Hz tonundan (ya da 1. parçadaki 1 kHz mono tondan) ölçülür.

### İzleme · 315 Hz (9–14. parçalar)
Her seviye çaldıkça tabloya eklenir (THD, 2.–20. harmonik). Altı seviye de çalındığında satırlar 50–100 µm olarak adlandırılır. %3'ün üzeri kırmızı. Hangi kanalın önce bozulduğuna göre anti-skating önerisi verilir: sağ kanal önce bozuluyorsa artır, sol kanal önce bozuluyorsa azalt (genel kural). Önce baskı kuvvetinin doğru olduğundan emin ol.

Ultimate Analogue Test LP'de izleme testi tek parçadır (2. yüz 1. parça): 315 Hz tonu +12 dB'ye kadar sürekli yükselir. Seviye her 1,5 dB yükseldiğinde tabloya yeni bir satır eklenir; satırlar ilk seviyeye göre dB olarak etiketlenir.

### Frekans yanıtı ve kanal ayrımı (1–4. parçalar)
Tarama ilerledikçe eğri çizilir, 1 kHz = 0 dB. Ölçüm, phono preamp'in RIAA eğrisi ve kafanın yük empedansı dahil tüm zincirin yanıtıdır.

Seri noktaları ve izleme tablosu Ableton projesiyle birlikte kaydedilir.

## Geliştirme

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target ig_tests && ./build/ig_tests
```
`core/` JUCE'tan bağımsız ölçüm kodudur ve `tests/` içindeki sentetik sinyallerle (bilinen hız, sızıntı, harmonik, wow ve frekans yanıtı) test edilir. `tools/snapshot.cpp`, sentetik test plağı sinyallerini eklentiden geçirip arayüzün ekran görüntüsünü alır; CI'da `snapshots-…` paketinde bulunur.
