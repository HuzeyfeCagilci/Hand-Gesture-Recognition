"""Compare the C DMA -> UART model input against two Python echo windows."""
import io
from pathlib import Path
import sys
import zlib
import numpy as np
from scipy.signal import butter, sosfilt

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import record

wire = sys.stdin.buffer.read()
frames = record.TENSOR_SHAPE[-1]
assert frames == 16 and wire.startswith(b"ECHO0200\n")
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

# Legacy devices send 96 or 160 frames per checksum. Split without loss.
for count in (96, 160):
    old = np.arange(count * 2 * 60, dtype="<f4").reshape(count, 2, 60)
    b = old.tobytes()
    packet = b"ECHO2F32\n" + b + zlib.adler32(b).to_bytes(4, "little")
    reader = record.tensor_windows(io.BytesIO(packet))
    joined = np.concatenate([next(reader) for _ in range(count // 16)], axis=2)
    np.testing.assert_array_equal(joined, old.transpose(1, 2, 0))

class Fragmented(io.BytesIO):
    def read(self, n):
        return super().read(min(17, n))

reader = record.tensor_windows(Fragmented(b"partial" + wire))
a, b = next(reader), next(reader)
np.testing.assert_allclose(b[1, :, 0], abs(b[0, :, 0]) - abs(a[0, :, -1]), atol=1e-7)
print("PASS 200 ms, fragmented UART, continuous differences, legacy 96/160")
