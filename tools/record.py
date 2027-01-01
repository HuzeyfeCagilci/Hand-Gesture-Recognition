"""STM32 sesini belleğe al ve mikrofon kanallarını ayrı göster."""
import argparse
from datetime import datetime
from pathlib import Path
import wave
import math
import time
import zlib

RECORDINGS = Path(__file__).resolve().parents[1] / "recordings"
RATE = 48_000
SECONDS = 10
HEADER = b"PCM48K16\n"
FMCW_HEADER = b"FMCW4816\n"
FILTERED_HEADER = b"FMCW15BP\n"
STEREO_HEADERS = (b"ST48K16L\n", b"ST48FMCW\n")
PROFILES = {
    STEREO_HEADERS[0]: "Stereo · sol ve sağ · hoparlör kapalı",
    STEREO_HEADERS[1]: "Stereo · sol ve sağ · 15–18 kHz FMCW",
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
    """Stereo için (örnek, 2) int16 dizisi, eski mono profiller için PCM baytları."""
    samples = _sample_count(seconds)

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
                                   "Stereo için build/Debug/stm_1.elf, mono FMCW için build/WatchHand/stm_1.elf, "
                                   "sessiz kayıt için build/MicRecord/stm_1.elf dosyasını kontrol et.")
            if not audio and not data:
                raise TimeoutError("Seri port açıldı ama 3 saniye boyunca hiç veri gelmedi.")
            break

        data.extend(port.read(4096))
        if active_header is None and (TENSOR_HEADER in data or LEGACY_HEADER in data):
            raise ProfileError("Kart EchoTensor gönderiyor. İki mikrofon için build/Debug/stm_1.elf yükle.")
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
        channels = 2 if header in STEREO_HEADERS else 1
        packet_bytes = len(header) + channels * PCM_BYTES + 4
        if len(data) < packet_bytes:
            continue
        pcm = data[len(header):packet_bytes - 4]
        checksum = int.from_bytes(data[packet_bytes - 4:packet_bytes], "little")
        if zlib.adler32(pcm) != checksum:
            del data[:len(HEADER)]
            if audio:
                print("\nBozuk paket alındı. Kayıt yeniden başlıyor.")
                audio.clear()
            continue

        del data[:packet_bytes]
        if active_header != header:
            if audio:
                raise OSError("Kayıt sırasında kart profili değişti. Kaydı tekrarla.")
            if filter_audio is False and header == FILTERED_HEADER:
                raise ProfileError("STM32 sesi zaten filtreliyor. Ham FMCW için WatchHandRaw profilini yükle.")
            active_header = header
            print(PROFILES[header])
        # Son paketi de doğruladıktan sonra yalnızca istediğimiz örnekleri al.
        target = samples * channels * 2
        audio.extend(pcm[:target - len(audio)])
        last_packet = time.monotonic()
        elapsed = len(audio) / (2 * channels * RATE)
        print(f"\rKayıt  {elapsed:g} / {seconds:g} s", end="", flush=True)
        if len(audio) == target:
            print()
            if channels == 2:
                import numpy as np
                stereo = np.frombuffer(audio, dtype="<i2").reshape(-1, 2)
                if filter_audio:
                    return np.column_stack([butterworth(ch) for ch in stereo.T])
                return stereo
            if filter_audio and active_header != FILTERED_HEADER:
                import numpy as np
                print("15–18 kHz Butterworth (Python)")
                return butterworth(np.frombuffer(audio, dtype="<i2")).tobytes()
            return audio
    raise TimeoutError(f"\n{seconds:g} saniyelik kayıt tamamlanamadı. "
                       "Seri portu ve karttaki kayıt profilini kontrol et.")


TENSOR_HEADER = b"ECHO0200\n"
LEGACY_HEADER = b"ECHO2F32\n"
TENSOR_SHAPE = (2, 60, 16)


def tensor_windows(port, timeout=6):
    """Her doğrulanmış paketten 200 ms (2 × 60 × 16) pencereler üret."""
    import numpy as np

    channels, lags, frames = TENSOR_SHAPE
    header = len(TENSOR_HEADER)
    stride = channels * lags * 4
    size = header + stride * frames + 4
    data = bytearray()
    deadline = time.monotonic() + timeout
    received = errors = 0
    warned = False
    while True:
        if time.monotonic() >= deadline:
            if not received:
                raise TimeoutError("Seri porttan hiç veri gelmedi. Kartı ve seçili portu kontrol et.")
            raise TimeoutError(f"{received} bayt okundu, {errors} bozuk paket. "
                               "Geçerli pencere tamamlanamadı. Derleme profilini kontrol et.")
        start = min((data.index(h) for h in (TENSOR_HEADER, LEGACY_HEADER) if h in data),
                    default=-1)
        if start < 0:
            if any(h in data for h in PROFILES) or b"24,18000," in data:
                raise ProfileError("Model girdisi için EchoTensor profilini karta yükle.")
            del data[:1 - header]
            need = size - len(data)
        else:
            del data[:start]
            # Eski iki boyut aynı başlığı kullanıyor. Önce kısa paketin
            # sağlama toplamını dene. Bir sonraki paketten veri tüketme.
            candidates = (96, 160) if data.startswith(LEGACY_HEADER) else (frames,)
            for count in candidates:
                end = header + count * stride
                need = end + 4 - len(data)
                if need > 0:
                    break
                payload = data[header:end]
                if zlib.adler32(payload) != int.from_bytes(data[end:end + 4], "little"):
                    continue
                del data[:end + 4]
                if count != frames and not warned:
                    print(f"Eski yazılım {count} tarama gönderiyor. Python paketi 200 ms'ye "
                          "bölüyor. Düşük gecikme için güncel ELF dosyasını yükle.")
                    warned = True
                values = np.frombuffer(payload, dtype="<f4").reshape(count, channels, lags)
                for i in range(0, count, frames):
                    yield values[i:i + frames].transpose(1, 2, 0).copy()
                deadline = time.monotonic() + timeout
                received = errors = 0
                break
            else:
                errors += 1
                del data[:header]
                continue
            if need <= 0:
                continue
        chunk = port.read(min(4096, need))
        received += len(chunk)
        data.extend(chunk)


def receive_tensor(port, timeout=6):
    """Tek bir bitişik float32 penceresi al (kanal, gecikme, zaman)."""
    return next(tensor_windows(port, timeout))


def capture_tensors(port_name, count=1):
    """Portu bir kez aç ve (pencere, kanal, gecikme, zaman) dizisi döndür."""
    import numpy as np
    import serial

    if not isinstance(count, int) or count < 1:
        raise ValueError("Pencere sayısı pozitif bir tam sayı olmalı.")
    result = np.empty((count, *TENSOR_SHAPE), dtype=np.float32)
    with serial.Serial(port_name, 2_000_000, timeout=0.1) as port:
        windows = tensor_windows(port)
        for i in range(count):
            result[i] = next(windows)
    return result


def capture_tensor(port_name):
    return capture_tensors(port_name)[0]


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
    """Adlandırılmış 16 bit kayıtları ortak zaman, genlik ve renk ölçeğinde çiz."""
    import matplotlib.pyplot as plt
    import numpy as np

    if not recordings:
        raise ValueError("Önce en az bir kayıt al.")
    signals = {}
    for name, pcm in recordings.items():
        if isinstance(pcm, np.ndarray) and pcm.ndim == 2:
            if pcm.shape[1] != 2:
                raise ValueError("Stereo veri iki sütun içermeli.")
            for i, label in enumerate(("Mikrofon 1 · Sol", "Mikrofon 2 · Sağ")):
                signals[f"{name} · {label}" if name else label] = pcm[:, i]
        else:
            signals[name] = np.frombuffer(pcm, dtype="<i2")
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
    fig.canvas.manager.set_window_title("Mikrofon · 48 kHz · 16 bit")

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


def list_wavs():
    """Proje kayıtlarını en yeni dosyadan başlayarak sırala."""
    return sorted(RECORDINGS.glob("*.wav"), key=lambda p: p.stat().st_mtime_ns, reverse=True)


def class_label(label):
    """Sınıfı dosya adı için hazırla. Boş değer etiketsiz kayıt demektir."""
    name = "_".join(label.split())
    if any(not (c.isalnum() or c in "_-") for c in name) or len(name.encode()) > 200:
        raise ValueError("Sınıf için harf, rakam, boşluk, - veya _ kullan (en fazla 200 bayt).")
    return name


def save_wav(samples, *, label=""):
    """Yeni bir 48 kHz, 16 bit PCM WAV oluştur ve yolunu döndür."""
    import numpy as np

    if isinstance(samples, (bytes, bytearray)):
        samples = np.frombuffer(samples, dtype="<i2")
    x = np.asarray(samples)
    if x.ndim == 1:
        x = x[:, None]
    if x.ndim != 2 or x.shape[1] not in (1, 2) or not x.size or x.dtype != np.int16:
        raise ValueError("Boş olmayan mono veya stereo int16 kayıt gerekli.")
    RECORDINGS.mkdir(parents=True, exist_ok=True)
    prefix = class_label(label) or "kayit"
    path = RECORDINGS / f"{prefix}_{datetime.now():%Y%m%d_%H%M%S_%f}.wav"
    with path.open("xb") as output, wave.open(output, "wb") as wav:
        wav.setnchannels(x.shape[1])
        wav.setsampwidth(2)
        wav.setframerate(RATE)
        wav.writeframes(x.astype("<i2", copy=False).tobytes())
    print(f"Kaydedildi: {path}")
    return path


def load_wav(path):
    """Ses kartı veya seri bağlantı gerektirmeden mono/stereo WAV oku."""
    import numpy as np

    with wave.open(str(path), "rb") as wav:
        channels = wav.getnchannels()
        if channels not in (1, 2) or wav.getframerate() != RATE or wav.getsampwidth() != 2:
            raise ValueError("48 kHz, 16 bit PCM mono veya stereo WAV gerekli.")
        frames = wav.getnframes()
        raw = wav.readframes(frames)
    if not frames or len(raw) != frames * channels * 2:
        raise ValueError("WAV boş veya eksik.")
    x = np.frombuffer(raw, dtype="<i2").copy()
    return x.reshape(-1, 2) if channels == 2 else x


def capture(port_name, seconds=SECONDS, *, filter_audio=None):
    """Stereo int16 dizisi veya mono PCM baytlarını döndür."""
    import serial

    _sample_count(seconds)  # Geçersiz süre için seri portu açma.
    print("Kayıt 1 saniye sonra başlayacak.", flush=True)
    time.sleep(1)
    with serial.Serial(port_name, 2_000_000, timeout=0.1) as port:
        port.reset_input_buffer()
        return receive(port, seconds, filter_audio=filter_audio)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", nargs="?", default="/dev/ttyACM0")
    parser.add_argument("--load", type=Path, help="Seri portu açmadan kayıtlı WAV dosyasını göster")
    parser.add_argument("--no-save", action="store_true", help="Yalnızca bellekte tut")
    parser.add_argument("--seconds", type=float, default=SECONDS, help="Kayıt süresi (s)")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--raw", dest="filter_audio", action="store_false", help="Yalnızca ham ses kabul et")
    mode.add_argument("--filter", dest="filter_audio", action="store_true", help="15–18 kHz filtresini uygula")
    parser.add_argument("--preview-fmcw", action="store_true", help="Kart olmadan FMCW referansını çiz")
    parser.set_defaults(filter_audio=None)
    args = parser.parse_args()
    if args.preview_fmcw:
        plot_fmcw()
        return
    try:
        if args.load:
            pcm = load_wav(args.load)
        else:
            pcm = capture(args.port, args.seconds, filter_audio=args.filter_audio)
            if not args.no_save:
                save_wav(pcm)
    except (OSError, ValueError, wave.Error, EOFError) as error:
        parser.exit(1, f"{error}\n")
    plot_audio(pcm)


if __name__ == "__main__":
    main()
