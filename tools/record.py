"""WatchHand veya MicRecord akışından sesi belleğe al ve göster."""
import argparse
import math
import time
import zlib

RATE = 48_000
SECONDS = 10
HEADER = b"PCM48K16\n"
FMCW_HEADER = b"FMCW4816\n"
FILTERED_HEADER = b"FMCW15BP\n"
PROFILES = {
    HEADER: "MicRecord · hoparlör kapalı",
    FMCW_HEADER: "WatchHand · ham FMCW",
    FILTERED_HEADER: "WatchHand · 15–18 kHz Butterworth (STM32)",
}
CHIRP_SAMPLES = 600
PCM_BYTES = 9600 * 2
PACKET_BYTES = len(HEADER) + PCM_BYTES + 4


class ProfileError(OSError):
    """Kart profili istenen kayıtla uyuşmuyor."""


def _sample_count(seconds):
    if not math.isfinite(seconds) or round(seconds * RATE) < 1:
        raise ValueError("Süre en az bir örnek verecek kadar uzun ve pozitif olmalı.")
    return round(seconds * RATE)


def receive(port, seconds=SECONDS, *, filter_audio=None):
    """None ile paketi olduğu gibi al. True filtreli, False ham ses ister."""
    target = 2 * _sample_count(seconds)  # 16 bit mono

    data = bytearray()
    audio = bytearray()
    active_header = None
    csv_seen = False
    start = last_packet = time.monotonic()
    while time.monotonic() - start < max(30, 3 * seconds):
        if time.monotonic() - last_packet >= 3:
            if active_header is None and csv_seen:
                raise ProfileError("3 saniye içinde geçerli ses paketi alınamadı. "
                                   "Seri akışta 18 kHz testine ait CSV verisi görüldü. "
                                   "FMCW ve kayıt için build/WatchHand/stm_1.elf, "
                                   "sessiz kayıt için build/MicRecord/stm_1.elf dosyasını kontrol et.")
            if not audio and not data:
                raise TimeoutError("Seri port açıldı ama 3 saniye boyunca hiç veri gelmedi.")
            break

        data.extend(port.read(4096))
        if active_header is None and TENSOR_HEADER in data:
            raise ProfileError("Kart EchoTensor gönderiyor. record.capture_tensor(PORT) kullan.")
        # Eski CSV satırları veya PCM içindeki benzer baytlar geçerli paketi engellemesin.
        if active_header is None and not csv_seen:
            csv_seen = b"range_step,target_hz," in data or b"24,18000," in data
        if len(data) < PACKET_BYTES:
            continue

        # Bir okuma sonraki paketin başını da içerebilir.
        pos = min((data.index(h) for h in PROFILES if h in data), default=-1)
        if pos != 0:
            if audio:
                print("\nPaket sınırı kayboldu. Kayıt yeniden başlıyor.")
                audio.clear()
            if pos < 0:
                del data[:1 - len(HEADER)]  # Bölünmüş başlığı koru.
                continue
            del data[:pos]
            if len(data) < PACKET_BYTES:
                continue

        header = bytes(data[:len(HEADER)])
        pcm = data[len(HEADER):PACKET_BYTES - 4]
        checksum = int.from_bytes(data[PACKET_BYTES - 4:PACKET_BYTES], "little")
        if zlib.adler32(pcm) != checksum:
            del data[:len(HEADER)]
            if audio:
                print("\nBozuk paket alındı. Kayıt yeniden başlıyor.")
                audio.clear()
            continue

        del data[:PACKET_BYTES]
        if active_header != header:
            if audio:
                raise OSError("Kayıt sırasında kart profili değişti. Kaydı tekrarla.")
            if filter_audio is False and header == FILTERED_HEADER:
                raise ProfileError("STM32 sesi zaten filtreliyor. Ham FMCW için WatchHandRaw profilini yükle.")
            active_header = header
            print(PROFILES[header])
        # Son paketi de doğruladıktan sonra yalnızca istediğimiz örnekleri al.
        audio.extend(pcm[:target - len(audio)])
        last_packet = time.monotonic()
        elapsed = len(audio) / (2 * RATE)
        print(f"\rKayıt  {elapsed:g} / {seconds:g} s", end="", flush=True)
        if len(audio) == target:
            print()
            if filter_audio and active_header != FILTERED_HEADER:
                import numpy as np
                print("15–18 kHz Butterworth (Python)")
                return butterworth(np.frombuffer(audio, dtype="<i2")).tobytes()
            return audio
    raise TimeoutError(f"\n{seconds:g} saniyelik kayıt tamamlanamadı. "
                       "Seri portu ve karttaki kayıt profilini kontrol et.")


TENSOR_HEADER = b"ECHO2F32\n"
TENSOR_SHAPE = (2, 60, 160)


def tensor_windows(port, timeout=6):
    """Ardışık pencereler üret. Eski 96 sütunluk paketlerin artan kısmını koru."""
    import numpy as np

    channels, lags, frames = TENSOR_SHAPE
    header = len(TENSOR_HEADER)
    stride = channels * lags * 4
    size = header + stride * frames + 4
    legacy_size = header + stride * 96 + 4
    data = bytearray()
    pending = bytearray()
    legacy = False
    while True:
        deadline = time.monotonic() + timeout
        received = errors = 0
        while len(pending) < frames * stride:
            if time.monotonic() >= deadline:
                if not received:
                    raise TimeoutError("Seri porttan hiç veri gelmedi. Kartı ve seçili portu kontrol et.")
                raise TimeoutError(f"{received} bayt okundu, {errors} bozuk paket. "
                                   "Geçerli pencere tamamlanamadı. Derleme profilini kontrol et.")
            chunk = port.read(min(4096, size - len(data)))
            received += len(chunk)
            data.extend(chunk)
            start = data.find(TENSOR_HEADER)
            if start < 0:
                if any(h in data for h in PROFILES) or b"24,18000," in data:
                    raise ProfileError("Model girdisi için Debug, Release veya EchoTensor profilini karta yükle.")
                if len(data) >= header:
                    pending.clear()
                    del data[:1 - header]
                continue
            if start:
                pending.clear()
                del data[:start]
            # Önceki yazılım aynı başlığı kullanır. Sonraki başlığı ve sağlama
            # toplamını birlikte denetle. Önceden okunan baytları kaybetme.
            packet_size = size
            if frames > 96 and data.startswith(TENSOR_HEADER, legacy_size):
                packet_size = legacy_size
            elif legacy and len(data) >= legacy_size:
                packet_size = legacy_size
            if len(data) < packet_size:
                continue
            payload = data[header:packet_size - 4]
            if zlib.adler32(payload) != int.from_bytes(data[packet_size - 4:packet_size], "little"):
                errors += 1
                pending.clear()
                legacy = False
                del data[:header]
                continue
            if packet_size == legacy_size and frames > 96 and not legacy:
                print(f"Kart 96 tarama gönderiyor. Python {frames} taramalık pencereler oluşturuyor.")
                legacy = True
            pending.extend(payload)
            del data[:packet_size]
        values = np.frombuffer(pending[:frames * stride], dtype="<f4")
        del pending[:frames * stride]
        yield values.reshape(frames, channels, lags).transpose(1, 2, 0).copy()


def receive_tensor(port, timeout=6):
    """Tek bir bitişik float32 penceresi al (kanal, gecikme, zaman)."""
    return next(tensor_windows(port, timeout))


def capture_tensor(port_name):
    import serial

    with serial.Serial(port_name, 2_000_000, timeout=0.1) as port:
        return receive_tensor(port)


def fmcw_reference():
    """WatchHand vericisinin 600 örneklik tek taramasını üret (16 bit PCM)."""
    import numpy as np

    n = np.arange(CHIRP_SAMPLES)
    t = n / RATE
    phase = 2 * np.pi * (15000 * t + 120000 * t**2)
    edge = np.minimum(n, CHIRP_SAMPLES - 1 - n)
    gain = 0.5 - 0.5 * np.cos(np.pi * np.minimum(edge / 12, 1))
    return np.rint(3200 * gain * np.sin(phase)).astype("<i2")


def echo_profile(samples):
    """15–18 kHz kayıttan (gecikme, tarama) düzeninde P ve Δ|P| üret."""
    import numpy as np
    from scipy.signal import correlate

    rx = np.asarray(samples, dtype=float)
    tx = fmcw_reference().astype(float)
    length = len(tx)
    if rx.ndim != 1 or rx.size < 3 * length or not np.isfinite(rx).all():
        raise ValueError("En az 37,5 ms uzunluğunda geçerli bir mono kayıt gerekli.")
    if np.ptp(rx) == 0:
        raise ValueError("Sabit sinyalde tarama başlangıcı bulunamadı.")

    # Tam örtüşen konumları tut. Ölçek bütün taramalarda aynı kalır.
    corr = correlate(rx, tx, mode="valid", method="fft") / np.dot(tx, tx)
    # İlk 16 taramadaki kararlı tepeyi doğrudan yol varsay. Hareketi
    # silmemek için her taramayı bağımsız olarak yeniden hizalama.
    count = min(16, corr.size // length)
    sync = corr[:count * length].reshape(count, length)
    start = np.argmax(np.median(np.abs(sync), axis=0))
    lags = 60
    starts = np.arange(start, corr.size - lags + 1, length)
    original = corr[starts + np.arange(lags)[:, None]]
    differential = np.diff(np.abs(original), axis=1)
    return original, differential


def echo_window(original, differential, start=0, *, frames=96):
    """Seçilen sayıda fark ve bunlara karşılık gelen güncel taramalar. Normalizasyon yok."""
    import numpy as np

    if frames < 1 or start < 0 or start + frames > differential.shape[1]:
        raise ValueError(f"Seçilen başlangıçtan sonra {frames} fark karesi gerekli.")
    return np.stack((original[:, start + 1:start + 1 + frames], differential[:, start:start + frames]))


def plot_echo(original, differential, title=""):
    """İlk hizalanmış taramayı t=0 kabul et. Farkı güncel taramada göster."""
    import matplotlib.pyplot as plt
    import numpy as np

    dt = CHIRP_SAMPLES / RATE
    # A tensor includes the difference against the preceding window at t=0.
    first_diff = (original.shape[1] - differential.shape[1] - 0.5) * dt
    end = (original.shape[1] - 0.5) * dt
    fig, axes = plt.subplots(2, 1, figsize=(12, 6), sharex=True, layout="constrained")
    if title:
        fig.suptitle(title)
    peak = max(float(np.max(np.abs(original))), 1e-15)
    # Sayısal yuvarlama hatasını hareket gibi gösterme.
    limit = max(float(np.percentile(np.abs(differential), 99.5)),
                float(np.max(np.abs(differential))) * 0.05, peak * 1e-9)
    for ax, matrix, name, cmap, low, high, left in [
        (axes[0], np.abs(original), "Yankı profili  |P|", "inferno", 0, peak, -dt / 2),
        (axes[1], differential, "Diferansiyel yankı profili  Δ|P|", "RdBu_r", -limit, limit, first_diff),
    ]:
        im = ax.imshow(matrix, origin="lower", aspect="auto", interpolation="nearest",
                       extent=(left, end, -0.5, matrix.shape[0] - 0.5),
                       cmap=cmap, vmin=low, vmax=high)
        ax.set_title(name, loc="left")
        ax.set_ylabel("Bağıl gecikme (örnek)")
        fig.colorbar(im, ax=ax)
    axes[1].set_xlabel("İlk hizalanmış taramadan itibaren süre (s)")
    axes[1].set_xlim(-dt / 2, end)
    plt.show()


def plot_fmcw():
    """Seri portu açmadan dört sentetik tarama göster."""
    import numpy as np

    plot_recordings({"Sentetik FMCW referansı": np.tile(fmcw_reference(), 4)},
                    frequency_range=(14, 19))


def plot_audio(pcm, *, time_range=None, frequency_range=(0, 24)):
    plot_recordings({"": pcm}, time_range=time_range, frequency_range=frequency_range)


def plot_recordings(recordings, *, time_range=None, frequency_range=(0, 24)):
    """Adlandırılmış 16 bit mono kayıtları ortak zaman, genlik ve renk ölçeğinde çiz."""
    import matplotlib.pyplot as plt
    import numpy as np

    if not recordings:
        raise ValueError("Önce en az bir kayıt al.")
    signals = {name: np.frombuffer(pcm, dtype="<i2") for name, pcm in recordings.items()}
    duration = max(len(x) for x in signals.values()) / RATE
    if time_range is None:
        time_range = (0, duration)
    if not 0 <= time_range[0] < time_range[1] <= duration:
        raise ValueError(f"Zaman aralığını 0 ile {duration:g} saniye arasında seç.")
    if not 0 <= frequency_range[0] < frequency_range[1] <= 24:
        raise ValueError("Frekans aralığını 0 ile 24 kHz arasında seç.")

    plt.close("MicRecord")
    count = len(signals)
    if count == 1:
        fig, axes = plt.subplots(2, 1, num="MicRecord", sharex=True, figsize=(12, 7),
                                 height_ratios=(1, 1.6), layout="constrained")
        rows = [axes]
    else:
        fig, rows = plt.subplots(count, 2, num="MicRecord", sharex=True, sharey="col",
                                 figsize=(13, 3.2 * count), layout="constrained")
    fig.canvas.manager.set_window_title("Mikrofon · 48 kHz · 16 bit mono")

    # 42,7 ms'lik standart pencere, 12,5 ms'lik taramaları birbirine karıştırır.
    # Kısa görünümde yalnızca seçili bölgenin çevresini hesapla.
    detail = round((time_range[1] - time_range[0]) * RATE) <= 9600
    size, nfft = (128, 512) if detail else (2048, 2048)
    hop = 8 if detail else max(240, math.ceil(duration * RATE / 4000))
    window = np.hanning(size)
    dt, df = hop / RATE, RATE / nfft / 1000
    for (name, raw), (wave, spect) in zip(signals.items(), rows):
        samples = raw.astype(np.float32) / 32768
        end = len(samples) / RATE
        label = f"{name} · {end:g} s" if name else "Dalga biçimi"
        wave.plot(np.arange(len(samples)) / RATE, samples, color="#007c83", lw=0.6)
        wave.set_title(label, loc="left", weight="bold")
        wave.set_ylabel("Genlik (tam ölçek)")
        wave.grid(alpha=0.2)

        padded = np.pad(samples, size // 2)
        first = min(len(samples), int(time_range[0] * RATE)) if detail else 0
        stop = math.ceil(time_range[1] * RATE) + hop if detail else None
        frames = np.lib.stride_tricks.sliding_window_view(padded, size)[first:stop:hop]
        magnitude = np.abs(np.fft.rfft(frames * window, n=nfft)) / window.sum()
        magnitude[:, 1:-1] *= 2
        db = 20 * np.log10(np.maximum(magnitude, 1e-6))
        left = first / RATE - dt / 2
        image = spect.imshow(db.T, origin="lower", aspect="auto", cmap="magma",
                             extent=(left, left + len(frames)*dt, -df/2, 24 + df/2),
                             vmin=-120, vmax=0, interpolation="nearest")
        spect.set_title("Spektrogram", loc="left", weight="bold")
        spect.set(ylabel="Frekans (kHz)", xlim=time_range, ylim=frequency_range)
        if end < duration:
            for ax in (wave, spect):
                ax.axvspan(end, duration, color="#e3e7eb", zorder=3)
    if count > 1:
        rows[-1][0].set_xlabel("Zaman (s)")
    rows[-1][1].set_xlabel("Zaman (s)")
    fig.colorbar(image, ax=[row[1] for row in rows], label="Seviye (dBFS)")
    plt.show()


def butterworth(samples):
    """48 kHz mono kaydın tamamını 15–18 kHz bandında sıfır fazlı süz."""
    import numpy as np
    from scipy.signal import butter, sosfiltfilt

    sos = butter(4, (15000, 18000), btype="bandpass", fs=RATE, output="sos")
    # Paket sınırlarında geçici tepki oluşmaması için kaydı tek seferde süz.
    padlen = min(3 * (2 * len(sos) + 1), len(samples) - 1)
    filtered = sosfiltfilt(sos, samples, padlen=padlen)
    return np.clip(np.rint(filtered), -32768, 32767).astype("<i2")


def capture(port_name, seconds=SECONDS, *, filter_audio=None):
    """Portu yalnızca kayıt süresince aç ve PCM verisini döndür."""
    import serial

    _sample_count(seconds)  # Geçersiz süre için seri portu açma.
    with serial.Serial(port_name, 2_000_000, timeout=0.1) as port:
        return receive(port, seconds, filter_audio=filter_audio)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", nargs="?", default="/dev/ttyACM0")
    parser.add_argument("--seconds", type=float, default=SECONDS, help="Kayıt süresi (s)")
    parser.add_argument("--raw", action="store_true", help="Ham kayıt iste (FMCW için WatchHandRaw gerekir)")
    parser.add_argument("--preview-fmcw", action="store_true", help="Kart olmadan FMCW referansını çiz")
    args = parser.parse_args()
    if args.preview_fmcw:
        plot_fmcw()
        return
    try:
        pcm = capture(args.port, args.seconds, filter_audio=not args.raw)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    plot_audio(pcm)


if __name__ == "__main__":
    main()
