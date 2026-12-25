"""Decode firmware loopback packets and check the actual TX sweep."""
import io
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import record


if __name__ == "__main__":
    stream = sys.stdin.buffer.read()
    assert stream.startswith(b"FMCW4816\n")
    pcm = record.receive(io.BytesIO(stream), 0.4)
    samples = np.frombuffer(pcm, dtype="<i2")
    # 9 x 480 discarded frames shift the start by 120 samples, not a whole chirp.
    chirp = record.fmcw_reference()
    assert len(chirp) == 600 and chirp[0] == chirp[-1] == 0
    assert np.array_equal(samples, np.tile(np.roll(chirp, -120), 32))
    # Independent local spectral peaks, not derived from the Python waveform.
    for center, expected in [(60, 15300), (300, 16500), (540, 17700)]:
        frame = samples[480 + center - 48:480 + center + 48]
        peak = np.abs(np.fft.rfft(frame * np.hanning(96), 4800)).argmax() * 10
        assert abs(peak - expected) <= 15, (peak, expected)
    print("PASS: WatchHand stereo DMA, 32 chirps, 15-18 kHz up-sweep, PCM framing and Python reference")
