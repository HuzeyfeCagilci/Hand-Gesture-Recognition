"""Check alignment, signed motion and window timing without an STM32."""
from pathlib import Path
import sys

import numpy as np
from scipy.signal import butter, sosfilt

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import record

tx = record.fmcw_reference().astype(float)
x = np.tile(np.roll(tx, 173), 800)
p, d = record.echo_profile(x)
assert p.shape == (60, 799) and d.shape == (60, 798)
assert np.argmax(abs(p[:, 0])) == 0
assert np.max(abs(d)) < 1e-10
# Insert a reflection 35 samples behind the direct path for one second.
x[192000:240000] += 0.4 * np.roll(x, 35)[192000:240000]
for signal in (x, sosfilt(butter(4, [15000, 18000], fs=48000,
                                 btype="bandpass", output="sos"), x)):
    p, d = record.echo_profile(signal)
    np.testing.assert_allclose(d, np.diff(np.abs(p), axis=1))
    assert d[35, 319] > 0.05 and d[35, 399] < -0.05
    assert np.max(abs(d[:, 330:390])) < 1e-10
    w = record.echo_window(p, d, 300)
    assert w.shape == (2, 60, 96)
    np.testing.assert_array_equal(w[0], p[:, 301:397])
    np.testing.assert_array_equal(w[1], d[:, 300:396])
for bad in (np.zeros(3000), tx, np.full(3000, np.nan)):
    try:
        record.echo_profile(bad)
    except ValueError:
        continue
    raise AssertionError("Invalid recording accepted")
print("PASS Echo profiles: offset, static, signed transitions, STM32 filter, windows")
