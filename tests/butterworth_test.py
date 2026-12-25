"""Check the notebook's 48 kHz filter using known tones and a packet boundary."""
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import record

t = np.arange(480000) / 48000
tones = [np.sin(2 * np.pi * f * t) for f in (1000, 16500, 21000)]
raw = np.rint(8000 * sum(tones)).astype("<i2")
filtered = record.butterworth(raw)
assert filtered.dtype == raw.dtype and filtered.shape == raw.shape
# Ignore the two outer edges, but include every internal 200 ms boundary.
mid = slice(480, -480)
gains = [2 * np.mean(filtered[mid] * tone[mid]) / 8000 for tone in tones]
assert abs(gains[1] - 1) < 0.001 and max(abs(gains[0]), abs(gains[2])) < 0.001
assert np.max(np.abs(filtered[mid] - 8000 * tones[1][mid])) < 5
for n in (1, 10, 27, 48):
    assert record.butterworth(raw[:n]).size == n
print("PASS Butterworth, 10 s, 1 / 16.5 / 21 kHz gains", np.round(gains, 6))
