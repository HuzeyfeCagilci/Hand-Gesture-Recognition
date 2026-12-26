"""Firmware UART loopback: channel order, signed PCM, recovery and duration."""
import io
import sys
from pathlib import Path
from contextlib import redirect_stdout

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import record

wire = sys.stdin.buffer.read()
if "--fmcw" in sys.argv:
    assert wire.startswith(b"ST48FMCW\n") and len(wire) == 2 * 38413
    stereo = record.receive(io.BytesIO(wire), 0.4)
    expected = np.tile(np.roll(record.fmcw_reference(), -120), 32)
    np.testing.assert_array_equal(stereo[:, 0], expected)
    np.testing.assert_array_equal(stereo[:, 1], -expected)
    print("PASS simultaneous FMCW TX and raw stereo RX over UART")
    sys.exit(0)

assert wire.startswith(b"ST48K16L\n")
assert len(wire) == 38413
n = np.arange(9600)
expected = np.column_stack((31*n, -17*n-101)).astype("<i2")
broken = bytearray(wire)
broken[1000] ^= 1
with redirect_stdout(io.StringIO()):
    for prefix in (b"", wire[902:], broken):
        x = record.receive(io.BytesIO(prefix + wire*2), 0.25)
        np.testing.assert_array_equal(x, np.tile(expected, (2, 1))[:12000])
    x = record.receive(io.BytesIO(wire*50), 10)
    assert x.shape == (480000, 2) and x.dtype == np.int16
    np.testing.assert_array_equal(x, np.tile(expected, (50, 1)))
print("PASS stereo 48 kHz, 480000 signed L/R pairs, checksum recovery")
