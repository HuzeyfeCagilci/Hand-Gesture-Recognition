"""Check delayed capture, PCM fidelity and offline CLI without microphone access."""
import io
import sys
import tempfile
import wave
import zlib
from pathlib import Path
from unittest.mock import patch

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import record

events = []
samples = np.arange(19200, dtype="<i2").reshape(-1, 2) - 9600
payload = samples.tobytes()
packet = b"ST48FMCW\n" + payload + zlib.adler32(payload).to_bytes(4, "little")


class Port(io.BytesIO):
    def reset_input_buffer(self):
        events.append("flush")
        self.seek(len(packet))

    def read(self, n):
        assert events == [1, "flush"]
        return super().read(n)


with tempfile.TemporaryDirectory() as directory, \
        patch.object(record, "RECORDINGS", Path(directory)), \
        patch("record.time.sleep", side_effect=events.append), \
        patch("serial.Serial", return_value=Port(packet * 2)) as serial, \
        patch.object(record, "plot_audio") as plot:
    with patch.object(sys, "argv", ["record.py", "--seconds", "0.15"]):
        record.main()
    path, = record.list_wavs()
    with wave.open(str(path)) as wav:
        assert wav.getparams()[:4] == (2, 2, 48000, 7200)
    with patch.object(sys, "argv", ["record.py", "--load", str(path)]):
        record.main()
    assert serial.call_count == 1 and events == [1, "flush"]
    np.testing.assert_array_equal(plot.call_args.args[0], samples[:7200])
    for mono in (samples[:, 0], samples[:, 0].tobytes()):
        saved = record.save_wav(mono)
        np.testing.assert_array_equal(record.load_wav(saved), samples[:, 0])
    assert len(record.list_wavs()) == 3
    assert path.name.startswith("kayit_")
    labeled = record.save_wav(samples, label="  açık   el  ")
    assert labeled.name.startswith("açık_el_")
    np.testing.assert_array_equal(record.load_wav(labeled), samples)
    with np.testing.assert_raises(ValueError):
        record.save_wav(samples, label="../test")
print("PASS 1 s delay, buffer reset, stereo/mono WAV and offline reload")
