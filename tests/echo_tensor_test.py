"""Compare the C DMA -> UART model input against two Python echo windows."""
import io
from pathlib import Path
import sys
import numpy as np
from scipy.signal import butter, sosfilt

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import record

wire = sys.stdin.buffer.read()
frames = record.TENSOR_SHAPE[-1]
assert len(wire) == 2 * (9 + 480 * frames + 4)
stream = io.BytesIO(wire)
tx = record.fmcw_reference().astype(float)
n = np.arange(9 * 480, 160 * 480 + 2 * frames * 600)
block = n // 480
delay = 20 + (block // 8) % 20
rx = tx[n % 600] + (block >= 160) * np.trunc(tx[(n - delay) % 600] / 2)
sos = butter(4, [15000, 18000], fs=48000, btype="bandpass", output="sos")
pcm = np.rint(sosfilt(sos, rx))
p, d = record.echo_profile(pcm)
# Calibration consumes 22 + 120 DMA halves. The next full sweep seeds the difference.
offset = np.argmax(abs(np.correlate(pcm[:1199], tx, "valid")))
first = (142 * 480 - offset + 599) // 600
for start in (first, first + frames):
    tensor = record.receive_tensor(stream)
    assert tensor.dtype == np.float32 and tensor.flags.c_contiguous
    assert tensor.shape == record.TENSOR_SHAPE
    expected = record.echo_window(p, d, start, frames=frames)
    error = abs(tensor - expected).max()
    assert error < 0.00005, error
    print("PASS tensor", tensor.shape, "max absolute error", error)
damaged = bytearray(wire)
damaged[80] ^= 1
for bad in (damaged, wire[230:]):
    np.testing.assert_array_equal(record.receive_tensor(io.BytesIO(bad)), tensor)

# A legacy device has the same magic but only 96 frames per checksum.
import zlib
legacy = np.arange(5 * 96 * 2 * 60, dtype="<f4").reshape(5, 96, 2, 60)
def packet(x):
    b = x.tobytes()
    return record.TENSOR_HEADER + b + zlib.adler32(b).to_bytes(4, "little")

old_wire = b"".join(packet(x) for x in legacy)
reader = record.tensor_windows(io.BytesIO(old_wire))
joined = np.concatenate([next(reader) for _ in range(3)], axis=2)
np.testing.assert_array_equal(joined, legacy.reshape(-1, 2, 60).transpose(1, 2, 0))
print("PASS legacy 96 -> 160, no dropped columns")
