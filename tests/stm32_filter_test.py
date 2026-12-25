"""Compare two complete firmware packets to one uninterrupted causal reference."""
import io
from pathlib import Path
import sys
import numpy as np
from scipy.signal import butter, sosfilt

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import record

stream = sys.stdin.buffer.read()
assert stream.startswith(b"FMCW15BP\n")
raw = np.tile(np.roll(record.fmcw_reference(), -120), 32)
sos = butter(4, (15000, 18000), fs=48000, btype="bandpass", output="sos")
expected = np.rint(sosfilt(sos, raw))
pcm = record.receive(io.BytesIO(stream), 0.4, filter_audio=True)
actual = np.frombuffer(pcm, dtype="<i2")
error = np.max(np.abs(expected - actual))
assert error <= 1, error
try:
    record.receive(io.BytesIO(stream), 0.2, filter_audio=False)
except record.ProfileError:
    pass
else:
    raise AssertionError("Filtered signal reported as raw")
print(f"PASS STM32 Butterworth across 40 DMA blocks, max error {error:g} LSB")
