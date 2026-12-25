# Mikrofonun frekans ölçüm aralığını deneme

Bu sürümün **varsayılan davranışı yalnızca frekans tarama testidir**.
`Debug`, `Release` ve `MicRange` presetlerinin hepsi sabit seviyeli saf sinüsler
çalar ve mikrofonu 48 kHz örneklemeyle ölçer. Marşın kaynak dosyası saklanmıştır,
ancak bu derlemelere bağlanmaz ve çalınmaz. Normal seri yayın ve FFT kaynakları
korunur; test CSV yayını ayrı dosyadan gelir. `main.c` mikrofonu 48 kHz'e alır;
`mic.c` saat kontrolünü ve snapshot kopyalama zaman sınırını buna göre seçer.
`.ioc` önceki 16 kHz yapılandırmasını korur. CubeMX ile yeniden kod üretmek
test için gerekli değildir.

## Derleme

```bash
export PATH="/home/cagilci/.local/share/stm32cube/bundles/gnu-tools-for-stm32/14.3.1+st.2/bin:$PATH"
cmake --preset Debug
cmake --build --preset Debug
```

Test dosyası: `build/Debug/stm_1.elf`. `Release` ve ayrı `MicRange` build dizinleri
de aynı frekans testini üretir. Preset ile yeniden configure etmek, daha önce
önbellekte kalan marş seçimini de test ayarıyla günceller. Test programının
karta ayrıca yüklenmesi gerekir; derlemek karttaki programı değiştirmez.
Bu çalışma kapsamında otomatik yükleme yapılmadı.

## Kartta ölçüm

1. Mikrofon: VDD=3V3, GND ortak, L/R=GND, SCK=PB10, WS=PB9, SD=PC3.
   Hoparlör amfisi: LRC=PB12, BCLK=PB13, DIN=PB15; mevcut çalışan besleme,
   SD/EN ve hoparlör bağlantısı korunur.
2. Hoparlör ve mikrofonu sabit konumda, örneğin 10 cm aralıklı ve birbirine
   dönük tut. Mesafeyi, amfi beslemesini/kazancını ve ortamı sonuçla birlikte
   kaydet. Ölçüm boyunca konumu değiştirme.
3. USART2/ST-Link seri portunu **115200, 8N1** ile aç. Terminalde ham CSV dosyası
   kaydını başlat; ardından test programı çalışırken resetle. İlk satır başlıktır.
4. Bir tur **78 saniye** sürer: 3 saniye sessiz ortam kaydı, ardından 25 frekansın
   her biri 3 saniye. Sürekli tekrar eder. En az bir tam tur ve sonraki turun
   sessizlik kısmını kaydet. Kaydı `mic_range.csv` olarak sakla.
5. Özetle:

   ```bash
   python3 tools/mic_range_summary.py mic_range.csv > mic_range_summary.csv
   ```

Test noktaları (Hz): 20, 30, 40, 50, 75, 100, 150, 200, 300, 500, 750,
1000, 1500, 2000, 3000, 4000, 5000, 6000, 7500, 10000, 12000, 14000,
16000, 18000, 20000. Step 0 sessizliktir. Çıkış iki kanala aynı saf sinüsü
verir; PCM tepe değeri 3200/32768, frekanstan bağımsızdır. Aynı PCM seviyesi
aynı akustik ses basıncı anlamına gelmez. DMA bir kez başlar; ton sınırlarında
5 ms rampalar vardır. Marştaki harmonikler ve vurgu zarfı kullanılmaz.

## CSV ve değerlendirme

Her 100 ms'de `range_step,target_hz,measured_hz,rms_ppm,status,settled,tone_state,`
`mic_sai_error,mic_dma_error,tx_sai_error,tx_dma_error,sample_rate_hz` gönderilir.
`NA`: geçerli frekans yok. `status=2`: baskın bileşen bulundu; `3`: eşik altında;
negatif: mikrofon hatası. `tone_state=1`: oynatma etkin. `rms_ppm`, mikrofon
verisinin DC çıkarılmış RMS değerinin 1.000.000 katıdır; dB SPL değildir.

Hedef ve tonun konumu oynatılmış DMA çerçevelerinden alınır. İlk 300 ms ve son
100 ms `settled=0` olur; özet bunları frekans karşılaştırmasına katmaz. Donanım
hataları, geçiş sırasında oluşsa da raporlanır. `audio_uart_failures` debugger'da
izlenebilir. Alıcı kaynaklı satır kaybını saptamak için örnek sayısı incelenmelidir.

Varsayılan mühendislik ölçütü: bir noktada en az 15 kararlı örnek ve bunların
en az %80'inde ±max(2 Hz, hedefin %2'si) frekans hatası. Bu mikrofonun üretici
doğruluk garantisi değildir. Sessizlik/NA sonuçları başarısız sayılır. Eksik
noktalar `UNTESTED`, az örnek `INSUFFICIENT`, hata bayrağı `HARDWARE_ERROR`
olarak kalır. Başarılı noktalar arasındaki denenmemiş frekanslar için bant
sürekliliği çıkarılmaz. Sınır veya boşluk çevresinde ikinci, daha sık tarama gerekir.

## Sonuçların sınırı

- Nominal mikrofon Fs=47991,071 Hz; Nyquist=23995,536 Hz. FFT bin aralığı
  23,433 Hz, 2048 örneklik pencere yaklaşık 42,675 ms. HSI nominal değerleri
  fiziksel saat kalibrasyonu değildir; hoparlör ve mikrofon aynı saat kaynağını
  kullandığından ortak frekans hatası bu testte gizlenebilir.
- Sentetik FFT kontrolünde 20 Hz yaklaşık 23,433 Hz; 30 Hz yaklaşık 23,433 Hz;
  40 Hz yaklaşık 37,914 Hz bulundu. Bu yapılandırma ile en alt frekansların
  hassas ölçülebildiği iddia edilemez. Düşük aralık için 16 kHz örneklemeli
  ayrı test veya daha uzun analiz penceresi gerekir.
- Sentetik sinüslerde 50 Hz–20 kHz test noktaları 1 Hz'den küçük hatayla bulundu.
  Bu yalnızca analiz yazılımı kanıtıdır; **henüz fiziksel bant ölçümü değildir**.
- Kart sonucu hoparlör/amfi + mesafe/oda + mikrofon + I2S + analiz zincirine
  aittir. Düşük veya yüksek frekansta başarısızlık tek başına mikrofon sınırı
  değildir. Mikrofonu tek başına karakterize etmek için kalibre kaynak/referans
  mikrofon gerekir. Başarısız noktada RMS'nin sessiz ortam kaydıyla karşılaştırılması
  ve harmonik/alias sonuçlarının incelenmesi gerekir.

## Yazılım doğrulaması

`bash tests/run_host_tests.sh`: normal marş ve mikrofon testleri, 48 kHz capture,
iki tam saf-sinüs taraması, CSV/settling/hata yolları ve sentetik FFT taraması.
`python3 tests/mic_range_summary_test.py`: eksik veri, NA/alias, geçiş ve donanım
hatalarının yanlışlıkla başarı sayılmaması. HAL host testleri gerçek akustiği veya
fiziksel I2S zamanlamasını emüle etmez.
