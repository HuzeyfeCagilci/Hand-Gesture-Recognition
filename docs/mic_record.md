# Mikrofon kayıtlarını karşılaştırma

## İki mikrofonla ham ses

**Debug** ve **Release** iki INMP441 mikrofonundan eşzamanlı, filtresiz PCM gönderir.
Hoparlör 15–18 kHz FMCW taramasını sürekli tekrarlar. Sessiz stereo kayıt için StereoSilent seç.
SCK = PB10, WS = PB9, SD = PC3, 3,3 V ve GND ortaktır.
L/R sol için GND, sağ için 3,3 V olmalıdır. [Stereo notebook](../tools/stereo.ipynb)
iki kanalın dalga biçimlerini ve spektrogramlarını ayrı gösterir.

```python
ses = record.capture(PORT, seconds=3)
dosya = record.save_wav(ses)
ses = record.load_wav(dosya)
sol, sag = ses.T
record.plot_audio(ses)
```

Stereo paketinde 9 bayt başlık, 9.600 adet sol/sağ çifti ve 4 bayt Adler-32
bulunur. Her örnek işaretli little-endian int16 değeridir. 200 ms’de 38.413
bayt, 2 Mbaud 8N1 hattının yaklaşık %96’sını kullanır. Bir DMA yarısı için
1.920 bayt aktarımı teorik olarak 9,6 ms sürer. Gerçek bağlantıda kesintisiz
çalışma kart ve ST-Link ile doğrulanmalıdır.

```bash
cmake --preset Debug
cmake --build --preset Debug
```

| Karta yüklenen dosya | Hoparlör | USART2 |
| --- | --- | --- |
| StereoSilent | Kapalı | `ST48K16L` · ham stereo |
| Debug, Release veya StereoFMCW | 15–18 kHz FMCW | `ST48FMCW` · ham stereo |
| `build/EchoTensor/stm_1.elf` | 15–18 kHz FMCW | `ECHO0200` · 2 × 60 × 16 tensör |
| `build/WatchHand/stm_1.elf` | 15–18 kHz FMCW | `FMCW15BP` · STM32 filtreli |
| `build/WatchHandRaw/stm_1.elf` | 15–18 kHz FMCW | `FMCW4816` · ham ses |
| `build/MicRecord/stm_1.elf` | Kapalı | `PCM48K16` başlıklı ses |
| `build/MicRange/stm_1.elf` | Sabit 18 kHz | CSV ölçüm sonuçları |

Derlemek karttaki yazılımı değiştirmez. Python karttan CSV alırsa ham sesi
geri oluşturamaz. Filtreli ses kaydı için `build/WatchHand/stm_1.elf` dosyasını yüklemek gerekir.
Notebook'un ilk hücresini yeniden çalıştırarak güncel Python modülünü yükle.

## WatchHand ile FMCW yayını

MAX98357A bağlantıları LRC = PB12, BCLK = PB13 ve DIN = PB15.
Kart çalıştığı sürece SAI2 dairesel DMA ile aynı 600 örneği iki kanalda tekrarlar.
Yayın notebook'taki kayıt hücresi bitince de sürer. SAI1, INMP441'in sol
kanalını eşzamanlı alır. Tek bir 200 ms kayıt paketi 16 tarama süresini kapsar.
Paket başlangıcı ile tarama başlangıcı hizalı kabul edilmez.

[WatchHand makalesinin 3.2 ve 3.3.1 bölümleri](https://arxiv.org/html/2602.21610v1)
18–21 kHz bandı, 48 kHz nominal örnekleme, 16 bit PCM ve 600 örneklik
tarama periyodu verir. Bu uyarlamada her 12,5 ms'de bir 15–18 kHz doğrusal yukarı tarama
kullanılır. Faz, saniye cinsinden t için `2π(15000t + 120000t²)` radyandır.
Mevcut sabit ton testindeki 3200 PCM tepe değeri korunur. Tarama sınırındaki
faz sıçramasını yumuşatmak için her uçta 12 örneklik yarım kosinüs uygulanır.
Bunlar karta özgü tercihlerdir. Fiziksel frekans, ses seviyesi ve mikrofon
yanıtı ölçülmemiştir. Makaledeki yankı
profili çıkarımı ve el pozu modeli bu adımın dışında kalır.

## Jupyter Notebook

[`tools/record.ipynb`](../tools/record.ipynb) dosyasını VS Code'da açıp Python
çekirdeği olarak `.venv/bin/python` veya `build/record-venv/bin/python` seç. JupyterLab ile açmak için
proje kökünde `build/record-venv/bin/jupyter-lab tools/record.ipynb` çalıştır.

İlk iki kod hücresini çalıştırıp portu ve fonksiyonları hazırla.
`record.plot_fmcw()` seri portu açmadan dört sentetik taramayı gösterir.
Her kaydı ayrı
bir hücrede al. Örneğin ortam sesi ve el hareketini karşılaştırmak için şu
çağrıları sırayla kullanabilirsin.

```python
ses1 = kayit_al(3, "Ortam")
ses2 = kayit_al(2.5, "Hareket")
karsilastir("Ortam", "Hareket")
```

`kayit_al()` varsayılan olarak 10 saniye alır. Ad verilmezse otomatik
numaralandırılır. Aynı ad ikinci kez kullanılırsa önceki veri korunur.
`kayitlar["Ortam"]` işaretli 16 bit NumPy dizisidir. Kayıtlar bellekte ve varsayılan olarak WAV dosyasında tutulur.

### STM32 üzerinde Butterworth filtresi

EchoTensor ve WatchHand profilleri 48 kHz mikrofon verisini 15–18 kHz
bandında süzer. Her 10 ms’de 480 örnek DMA tamponundan alınıp seri aktarımdan
önce işlenir. Dört ikinci dereceden bölüm (float32, DF2T) 32 bayt durum
saklar. Durum paketler arasında korunur. Başlangıçta ve DMA kaybında sıfırlanır.
Çıktı yuvarlanır ve 16 bit işaretli aralığa sınırlanır. Sağlama toplamı bu
örneklerden hesaplanır. Seri aktarım hızı ve paket boyutu değişmez.

Katsayılar `scipy.signal.butter(4, (15000, 18000), fs=48000, btype="bandpass", output="sos")`
ile üretilmiştir. Kart tek yönde çalışır. Kesimlerde yaklaşık 3 dB zayıflama
ve frekansa bağlı faz kayması beklenir. Yankı analizinde referansın fazını
buna göre değerlendirmek gerekir.

Python `FMCW15BP` paketlerini doğrudan kullanır. Ham paketlerde yalnızca `filtre=True` veya `--filter` ile
 çift yönlü Python filtresi çalışır (sıfır faz, kesimlerde yaklaşık
6 dB zayıflama). Ham FMCW için `cmake --preset WatchHandRaw` ve
`cmake --build --preset WatchHandRaw` komutlarıyla derleyip ilgili ELF’yi
yükle. Filtreli kartta `filtre=False` ve `--raw` açıklayıcı bir uyarı verir.

WatchHandRaw mono profilinde aynı kaydı Python filtresiyle karşılaştırmak için

```python
ham = kayit_al(3, "Ham", filtre=False)
if ham is not None:
    kayitlar["Filtreli"] = record.butterworth(ham)
    karsilastir("Ham", "Filtreli")
```

`karsilastir()` tüm kayıtları başlangıçlarına göre hizalar. Zaman, genlik
ve spektrogram renk ölçekleri ortaktır. Gri bölgelerde kayıt yoktur.
`karsilastir(zaman_s=(1, 2), frekans_khz=(14, 19))` ile seçtiğin bölgeyi
yeniden kayıt almadan inceleyebilirsin. Grafikler hücrenin altında gösterilir.
Tek tek taramaları görmek için `karsilastir(zaman_s=(0, 0.05), frekans_khz=(14, 19))`
çalıştır. En fazla 200 ms'lik görünümlerde spektrogram 128 örneklik Hann
penceresi ve 8 örneklik kayma kullanır. Uzun görünümdeki 2048 örneklik
pencere birkaç taramayı birlikte gösterir.
İşin bittiğinde çekirdeği kapat. Grafiğin notebook dosyasına eklenmesini
istemiyorsan kaydetmeden önce tüm çıktıları temizle.

## Bekleme ve kayıtları açma

Python, ses kaydı komutundan sonra 1 saniye bekler, seri portun giriş
tamponunu temizler ve ilk tam paketten itibaren seçilen süreyi toplar.
200 ms paket hizalaması ek gecikme yaratabilir. Hoparlör yayını sürer.

Stereo ve karşılaştırma notebook’ları WAV dosyalarını proje kökündeki
`recordings/` klasörüne tarih ve saat içeren adlarla kaydeder. Kapatmak
için `kaydet=False` seç. Önceki kayıtlara kart olmadan erişmek için kurulum
hücrelerini ve “Kayıtlı WAV dosyasını aç” bölümünü çalıştır.
`record.capture()` tek başına yalnızca veriyi döndürür.

```python
dosyalar = record.list_wavs()
if dosyalar:
    ses = record.load_wav(dosyalar[0])
    record.plot_audio(ses)
```

## Terminal

Seri terminali kapat ve proje kökünde çalıştır.

```bash
build/record-venv/bin/python tools/record.py
```

Ham veriyi görmek için `--raw` ekle. Kart olmadan referansı incelemek için aynı komuta `--preview-fmcw` ekle.

Varsayılan port `/dev/ttyACM0`. Farklı bir port için komutun sonuna örneğin
`/dev/ttyACM1` ekle. Süreyi seçmek için `--seconds 2.5` ekle. Varsayılan süre
10 saniyedir. Betik 200 ms'lik paketleri toplar, seri portu kapatır ve
WAV dosyasını yazıp grafikleri açar. `--no-save` ile kaydetmeyi kapatabilirsin.
Mevcut dosyayı okumak için `--load recordings/dosya.wav` kullan.

- Üstteki dalga biçimi genliği tam ölçeğe göre gösterir.
- Alttaki spektrogramda yatay eksen zaman, dikey eksen frekanstır.
  Parlak renkler daha güçlü bileşenleri gösterir. Renk ölçeği dBFS cinsindendir.
- Araç çubuğundaki büyüteçle bir alanı seç. İki grafiğin zaman ekseni birlikte
  yakınlaşır. Ev simgesi başlangıç görünümüne döner.

Paket başlığı veya sağlama toplamı hatası algılanırsa kayıt yeniden başlar.
Üç saniye geçerli paket alınamazsa betik hata verir. Toplam bekleme sınırı
30 saniye ile istenen sürenin üç katından büyük olanıdır.
Pakette sıra numarası bulunmadığı için bir paketin tamamı iz
bırakmadan kaybolursa bu durum tespit edilemez.

## Python ortamını ve sessiz kayıt profilini kurma

```bash
python3 -m venv build/record-venv
build/record-venv/bin/python -m pip install pyserial numpy scipy matplotlib PyQt6
build/record-venv/bin/python -m pip install jupyterlab ipykernel matplotlib-inline
cmake --preset MicRecord
cmake --build --preset MicRecord
```

Karta `build/MicRecord/stm_1.elf` dosyasını yükle. Bu profil INMP441'in sol
kanalını (L/R = GND) kullanır. Hoparlör sessiz kalır. Mevcut 18 kHz testi
yalnızca `MicRange` profilinde korunur.

Kart açılıştaki yaklaşık 90 ms'yi atlayıp sürekli yayın yapar. DMA bir sonraki
480 örneği alırken önceki 480 örnek USART2 üzerinden gönderilir (2.000.000 baud,
8N1). Her paket `FMCW15BP\n`, `FMCW4816\n` veya `PCM48K16\n` başlığı, 19.200 bayt mono PCM (işaretli 16 bit,
little-endian) ve PCM'in 4 baytlık Adler-32 sağlama toplamından (little-endian)
oluşur. Süre en yakın örneğe yuvarlanır. Son paket doğrulandıktan sonra fazla
örnekler atılır. 10 saniye için 48.000 Hz nominal hızla 480.000 örnek alınır. Mevcut PLL
ayarına göre hesaplanan hız yaklaşık 47.991 Hz, fiziksel süre yaklaşık 10,002 s'dir.
Gerçek hız için WS pini ölçülmelidir.

## EchoTensor ile model girdisi

```bash
cmake --preset EchoTensor
cmake --build --preset EchoTensor
```

Karta `build/EchoTensor/stm_1.elf` yükle. [Model girdisi notebook’u](../tools/echo_tensor.ipynb) ayrı çalışır.
İlk açılışta mikrofon ısınması, 16 taramanın medyan korelasyonu ile hizalama
ve bir pencerenin dolması için yaklaşık 1,7–1,8 saniye gerekir. Kalibrasyonda
her DMA çağrısında beş aday gecikme hesaplanır. Bu sırada düzeneği sabit tut.
Saat kayması sürekli düzeltilmez. DMA kaybında kalibrasyon yeniden başlar.

- `Echo_Process` 480 örnek alır. Dönüşü 15 olduğunda `Echo_Input()->input`
  bir sonraki işleme çağrısına kadar tamamlanmış, bitişik float32[2][60][16]
  girdisidir. 0. kanal referans enerjisine bölünmüş işaretli korelasyondur.
  1. kanal güncel büyüklük eksi önceki büyüklüktür. İlk fark için de önceki
  tarama tutulur. Pencereler örtüşmez ve 200 ms’de bir tamamlanır.
- Her seri paket `ECHO0200\n` başlığı, 7.680 bayt veri ve 4 bayt little-endian
  Adler-32 (yalnızca veri) içerir. UART 2.000.000 baud 8N1 kullanır.
  UART'ta her taramada bir sütun gönderilir. Tel sırası [16, 2, 60] ve veri
  türü little-endian float32'dir. Python doğrulamadan sonra [2, 60, 16] döndürür.
- `X = record.capture_tensor(PORT)[None, ...]` ile NCHW girdi alınır.
  Eğitimle belirlenen normalizasyon ve model çıkarımı bu aşamada yoktur.
  Cihazda çıkarım eklenirse süre ve bellek bütçesi yeniden ölçülmelidir.

`X = record.capture_tensors(PORT, 5)` tek bağlantıda beş pencere alır.
Şekli (5, 2, 60, 16) olur. Her pencereyi gelir gelmez işlemek için

```python
import serial
with serial.Serial(PORT, 2_000_000, timeout=0.1) as port:
    for pencere in record.tensor_windows(port):
        print(pencere.shape)
```

Döngüyü durdurmak için hücreyi kes. Eski `ECHO2F32` paketleri (96 veya
160 tarama) doğrulandıktan sonra bölünür. 200 ms gecikme için yeni yazılım
gerekir. Sağlama toplamı tutmayan paketler atlanır. Sıra numarası olmadığı
için eksiksiz zaman sürekliliği garanti edilmez.
