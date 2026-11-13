# INMP441 frekans ölçümü ve 100 ms seri çıkış

Reset sonrası `main.c`, çevre birimleri hazır olduğunda `AudioSerial_Start()`
çağırır ve ana döngüde `AudioSerial_Task()` çalıştırır. USART2 / PA2 TX,
115200 baud, 8 veri biti, parity yok, 1 stop biti (8N1) kullanılır.
Sonuçlar debugger'da da izlenebilir. Donanım üzerinde çalıştırma yapılmadı;
aşağıdaki kanıtlar derleme ve host testleridir.

## Her 100 ms'de güncel frekans

Örnek satırlar (CRLF sonlandırmalı):

```text
freq_hz=1000.0,status=2
freq_hz=NA,status=3
```

`status=1` başlangıç, `2` geçerli frekans, `3` sessizlik/eşik altı;
negatif değerler hata kodlarıdır. Başlangıçta, sessizlikte veya hatada eski
frekans gönderilmez. UART hataları `audio_uart_failures` sayacında tutulur.

`Audio_StreamStart()` DMA'yı çalışma anında circular moda geçirir. `.ioc` ve
üretilen MSP başlangıç ayarı normal DMA olarak kalır; tek seferlik
`Audio_MeasureOnce()` API'si normal DMA ile korunur ve gerekirse akışı durdurur.
İki mod aynı tamponu kullanır, eşzamanlı çağrılmamalıdır. Akışı durdurmak için
`Audio_StreamStop()` normal DMA ayarını geri yükler.

Sürekli akışta 4096 stereo çerçevelik halka tampon kullanılır. İlk iki tam
tur beklenir: yaklaşık 512 ms. Bundan sonra en son tamamlanmış 2048 çerçeve
ayrı bir snapshot tamponuna kopyalanır. Böylece kullanılan bütün örnekler
4224 çerçevelik başlangıç atma bölgesinin sonrasındadır. İlk geçerli seri
sonuç yaklaşık 600 ms'de, sonraki analizler 100 ms aralıklarla gelir.
2048 örnek yaklaşık 128 ms olduğundan ardışık pencereler örtüşür.

DMA sayacı okunarak tamamlanmamış sol/sağ çifti dışarıda bırakılır. Kopyalama
sırasında halka tamponun ilgili kısmı üzerine yazılırsa veya kopya 100 ms
gecikirse veri reddedilir. FFT yalnızca snapshot üzerinde çalışır. DMA tam tur
kesmesi 750 ms boyunca gelmezse akış timeout ile durur. Hata kontrolü ana
döngüde her çağrıda, FFT ve UART gönderimi 100 ms zamanlayıcısında yapılır.

Zamanlama SysTick tabanlı ana döngü zamanlamasıdır; kesmeler ve FFT süresi
kadar jitter olabilir. Bu sürümde fiziksel UART aralığı ve FFT'nin karttaki
süresi ölçülmedi. Ana döngüye uzun bloklayan işlemler eklemeyin; breakpoint
ve uzun duraklamalardan sonra telafi için peş peşe mesaj gönderilmez.

## İncelenen proje ve yapılan değişiklikler

- Uygulanabilir `AGENTS.md` bulunmadı. `.git` içeriği bu ortamda boş olduğundan
  Git status/diff alınamadı. Değişiklik öncesi ilgili dosyalar
  `/tmp/stm1-original` altına kopyalandı ve bunlarla karşılaştırıldı.
- `inmp441_frequency.c` yoktu. Mevcut `Core/Src/mic.c` incelendi:
  bozuk yorum, bağlanmamış `arm_math.h`, sabit 16000 Hz ve eksik DMA/IRQ
  yapılandırması vardı. İlk Debug derlemesi bu dosyada başarısız oldu.
- Firmware paketi STM32Cube FW_L4 V1.18.2; kopyalanmış HAL sürümü 1.13.6.
  Mevcut CMake/Ninja ve GNU Tools for STM32 14.3.1+st.2 korundu.
- `stm_1.ioc`: 16 kHz isteği, PLLSAI1, normal DMA, SAI/DMA IRQ,
  PC3 pull-down ve kullanıcının belirttiği RGT6 parça kodu.
- `main.c`: DMA saat/IRQ kurulumu SAI'den önce; `mic.h` kullanıcı include alanında.
- `stm32l4xx_hal_msp.c`: PLLSAI1, DMA2 Channel1 / Request1,
  peripheral-to-memory, memory increment, word/word, normal mode, handle bağlantısı.
- `stm32l4xx_it.c/.h`: DMA2_Channel1 ve SAI1 handler'ları HAL'e yönlendiriliyor.
- `mic.c/.h`: tek seferlik normal DMA ve sürekli circular DMA, başlangıç atma,
  sonuç/durum ve hata yönetimi. Yeni `audio_serial.c/.h`: 100 ms UART zamanlaması.
  Üst `CMakeLists.txt` bu dosyayı da derler.
- `audio_dsp.c/.h` ve `CMakeLists.txt`: projeye ait radix-2 kompleks FFT.
  CMSIS-DSP kullanılmıyor; yalnızca header eklenmiş bir bağımlılık kalmadı.
  Cortex-M4F / fpv4-sp-d16 / hard-float seçenekleri ve libm mevcut araç zincirinden.
- `tests/audio_dsp_test.c`, `tests/mic_capture_test.c`, `tests/run_host_tests.sh`:
  hesaplama ve HAL sınırı testleri. Sonar ve diğer çevre birimleri korunmuştur.
  Sonar örneği de PB10 kullanır; mikrofon bağlıyken Sonar çağrılarını etkinleştirmeyin.

## Saatler, veri biçimi ve bellek

CPU saati HSI16 / 2 × 20 / 2 = 80 MHz olarak kaldı.
PLLSAI1: aynı HSI16 ve ortak M=2, N=43, P=7.
VCO 344 MHz, SAI kernel 49.142857 MHz. Q/R çıkışları kullanılmıyor;
onların bölücüleri de /8 seçilerek hesaplanan çıkışları 43 MHz tutuldu.
Range 1 için VCO üst sınırı 344 MHz'tir.
[STM32L476 veri sayfası, PLL özellikleri](https://www.st.com/resource/en/datasheet/stm32l476rg.pdf).

L476'da `NoDivider=SAI_MASTERDIVIDER_ENABLE` (NODIV=0) gerekir.
HAL, 16 kHz isteği için MCKDIV=6 hesaplar:

```text
FS  = (16000000 / 2 * 43 / 7) / (2 * 6 * 256)
    = 15997.0238095 Hz  (16000 Hz isteğine göre -%0.018601)
SCK = FS * 64 = 1023809.52381 Hz
FFT bin aralığı = FS / 2048 = 7.81104678 Hz
```

Kod, RCC kernel frekansını ve CR1'deki MCKDIV'yi okuyarak
`audio_sample_rate_hz` hesaplar; FFT bu değeri kullanır. Bu nominal değerdir:
HSI toleransı fiziksel WS frekansını ve ölçüm doğruluğunu etkiler.
Mikrofona MCLK kablosu bağlanmaz; içerideki master clock bölücüsü yine kullanılır.
[RM0351, SAI clock generator ve SAI_xCR1](https://www.st.com/resource/en/reference_manual/rm0351-stm32l47xxx-stm32l48xxx-stm32l49xxx-and-stm32l4axxx-advanced-armbased-32bit-mcus-stmicroelectronics.pdf).

`HAL_SAI_InitProtocol(I2S_STANDARD, 24BIT, 2)`; asynchronous master receive,
rising-edge sampling, 64 SCK/çerçeve, 32 SCK aktif FS, önce sol sonra sağ,
iki aktif 32-bit slot sağlar. Mono modu kapalıdır.
RM0351'in internal FIFO ve data register açıklamalarına göre veri sağa
hizalıdır. DS=24 için `DR[23:0]` alınır; bit 23 yazılımda işaret genişletilir.
`>>8` uygulanmaz; 32-bit slot, DS=32 anlamına gelmez. Üst bayta güvenilmez.
Negatif örnekler ve uç değerler test edilmiştir.
[RM0351, SAI internal FIFOs / SAI_ADR; DMA2 request tablosu](https://www.st.com/resource/en/reference_manual/rm0351-stm32l47xxx-stm32l48xxx-stm32l49xxx-and-stm32l4axxx-advanced-armbased-32bit-mcus-stmicroelectronics.pdf).

Tek seferlik API çağrıldığında DMA 12544 word alır: 4224 başlangıç stereo çerçevesi ve ardından
2048 geçerli stereo çerçeve. İlk 4224 × 64 = 270336 SCK atılır; bu,
mikrofonun 2^18 başlangıç darbesinden fazladır. Başlangıç boyunca saatler
kesilmez. Geçerli sol veri `rx[2*(4224+i)]` konumundadır.
Nominal süreler: başlangıç 264.049 ms + kayıt 128.024 ms = 392.073 ms;
FFT sonrasında çalışır. Timeout 1500 ms; SysTick'in çalışmasını gerektirir.
[INMP441 veri sayfası, s.10–11](https://product.tdk.cn/system/files/dam/doc/product/sw_piezo/mic/mems-mic/data_sheet/inmp441.pdf).

DMA tamponu 50176 bayt; FFT real/imag toplam 16384 bayt: toplam 65 KiB.
Sürekli modda aynı DMA alanı tekrar kullanılır ve ayrıca 16384 bayt snapshot
ayrılır. Hepsi statik `.bss` içinde SRAM1'de; büyük stack tahsisi veya dinamik
bellek yok. Linker toplamı: SRAM1 87976/98304 bayt (%89.49;
2 KiB heap ve 2 KiB stack rezervi dahil), SRAM2 kullanılmıyor.
Linker scripti değiştirilmedi. Sonraki modüller eklenince map dosyasını yeniden kontrol edin.

## Sonuçlar ve durumlar

`detected_hz` yalnızca `audio_status==2` iken geçerlidir; diğer sonuçlarda 0'dır.
`audio_rms`, DC çıkarıldıktan sonra ve Hann uygulanmadan önce, 24-bit full-scale
değerine göre normalize RMS'tir. `audio_rms_min` debugger'dan değiştirilebilir;
başlangıç değeri 0.0002'dir ve ortama göre ayarlanmalıdır.

| audio_status | Anlamı |
|---|---|
| 0 | Henüz ölçüm yok |
| 1 | Kayıt sürüyor |
| 2 | Baskın bileşen bulundu |
| 3 | RMS eşik altında / sessiz; Hz geçersiz |
| -1 | Saat/veri/DMA yapılandırması veya analiz parametresi geçersiz |
| -2 | DMA başlatılamadı |
| -3 | Zaman aşımı |
| -4 | SAI veya DMA hatası |
| -5 | SAI/DMA durdurma hatası |

`audio_sai_error` ve `audio_dma_error` HAL hata bitlerini saklar.
Hata ve timeout yollarında DMA/SAI durdurulur, FIFO boşaltılır ve Block A IRQ
kaynakları maskelenir. Tekrar çağrı her seferinde başlangıç örneklerini atar.

Analiz: tam sayı toplamıyla DC çıkarma, simetrik Hann, 2048 noktalı FFT,
pozitif frekanslarda en güçlü güç bin'i, uygun komşularda log-power parabolik
interpolasyon. DC ve Nyquist hariçtir. İnterpolasyon, iki yakın tonu ayırma
çözünürlüğünü artırmaz. İnsan sesinin temel perdesini garanti etmez.

## Yeniden üretim ve doğrulama

Kurulu CubeMX 6.18.1'in UM1718'de belgelenen `-q` script modu geçici kopyada
tek seferlik sürüm hazırlanırken iki kez çalıştırıldı. Ürettiği SAI/DMA kaynakları ve kaydettiği `.ioc` bu projeye
aktarıldı. İkinci üretim `main.c` kullanıcı alanlarını, ölçüm/DSP dosyalarını ve
üst CMake dosyasını bayt düzeyinde korudu. Ek bir üretim adımı gerekmiyor.
`KeepUserCode=true` korunmuştur; uygulama kodu ayrı dosyalardadır.

CubeMX, mevcut X-CUBE-AI için `IP not ready for code generation`,
`IocParser` ve `Invalid RefComponent list` mesajları verdi, ancak SAI/DMA kod
üretimini `OK` ile bitirdi. AI ayarları aynen korunmuştur; AI üretiminin
sağlıklı olduğu iddia edilmiyor. Tam proje yeniden üretiminde bu mevcut AI
yapılandırması ayrıca incelenmelidir.

Bu makinede derleme için bundle'ın bin dizini PATH'e eklendi:

```bash
export PATH="/home/cagilci/.local/share/stm32cube/bundles/gnu-tools-for-stm32/14.3.1+st.2/bin:$PATH"
cmake --preset Debug
cmake --build --preset Debug
cmake --preset Release
cmake --build --preset Release
bash tests/run_host_tests.sh
```

Debug/Release derlemeleri başarılı, derleyici uyarısı yok. Host testlerinde
kartta derlenen aynı FFT/analiz C kaynağı kullanılır; CMSIS-DSP yerine test için
başka bir FFT/DFT ikamesi yapılmamıştır. HAL testinde register ve DMA/HAL
işlevleri taklittir; fiziksel I²S ve interrupt zamanlamasını doğrulamaz.
AddressSanitizer ve UndefinedBehaviorSanitizer açık; ortamın ptrace kısıtı
nedeniyle LeakSanitizer kapalıdır.

| Sentetik giriş | Ölçülen Hz | Durum |
|---|---:|---:|
| 440 Hz, 0.1 peak, 0.2 DC | 440.1213 | 2 |
| 1000 Hz, aynı seviye/DC | 1000.0151 | 2 |
| 3000 Hz, aynı seviye/DC | 3000.0447 | 2 |
| Eşik altı 440 Hz | 0 | 3 |
| Sabit DC / tam sessizlik | 0 | 3 |

100 ms UART zamanlaması, SysTick taşması, ısınma sırasında NA çıktısı,
halka sınırını geçen 2048 çerçevelik pencere, eksik stereo çiftin dışlanması,
sessizlikte NA, UART hata sayacı, akış timeout'u, IRQ zaman damgası yarışı ve
geciken snapshot'ın reddi de host HAL testinde doğrulandı.

Daha güçlü sağ kanalın reddi, iki tondan güçlünün seçimi, işaret genişletme,
başlangıç bölgesindeki farklı tonun atılması, DMA transfer sayısı, hata yolları,
SysTick taşması üzerinden timeout, yeniden çağrı ve geçersiz konfigürasyon da geçti.

## Kartta kısa kontrol

1. Debug ELF'i karta yükleyin. Verilen kablolama kullanılır:
   VDD=3V3, GND ortak, L/R=GND, SCK=PB10, WS=PB9, SD=PC3.
   Varsayım: modül CHIPEN'i zaten yüksek tutuyor. CHIPEN dışarı verilmişse
   VDD'ye bağlı olmalı. Mikrofon beslemesi saatlerden önce hazır olmalı.
   Veri sayfası SD'de 100 kΩ pull-down ve VDD yanında 100 nF bypass önerir;
   modülde bunların varlığını kontrol edin. PC3 dahili pull-down da etkin.
2. Seri terminali USART2 için 115200 / 8N1 açın. Sabit 1 kHz ton çalın;
   reset sonrasında ilk yaklaşık 600 ms `status=1`, ardından her 100 ms'de
   `freq_hz` satırı beklenir. Frekans yaklaşık 1000, status 2 olmalı.
3. Çalışırken 440 ve 3000 Hz tonlara geçin. Sonuç 128 ms analiz penceresi
   ve 100 ms rapor aralığı kadar gecikmeyle değişir. `detected_hz`,
   `audio_rms`, `audio_status`, `audio_sample_rate_hz` debugger'da korunur.
   Gerçek toleransı HSI ve ton kaynağının doğruluğu da belirler.
4. Sessizlikte gerekirse `audio_rms_min` değerini ortam RMS'inin üstüne
   çıkarın; `freq_hz=NA,status=3` beklenir. Tam sıfır örnekler bağlantı veya
   CHIPEN sorunu da olabilir. Hata durumunda negatif status gönderilir;
   yeniden başlatmak için resetleyin.
5. Logic analyzer varsa PB9'da yaklaşık 15.997 kHz, PB10'da yaklaşık
   1.024 MHz ve çerçeve başına 64 darbe kontrol edin. Sürekli modda saatler
   durmaz. UART TX başlangıçları nominal 100 ms aralıklı olmalı; analiz ve
   kesmelerden kaynaklanan jitter'ı da kontrol edin. Harici MCLK gerekmez.

Kart üzerinde SAI/DMA çalışması, kablolama, ses seviyesi ve fiziksel frekans
doğruluğu halen doğrulanmamıştır.
