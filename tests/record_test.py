"""Check 10 seconds of framing, recovery and sample order against firmware data."""
import io
from pathlib import Path
import struct
import sys
import zlib
from contextlib import redirect_stdout
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from record import ProfileError, receive


def packet(pcm):
    return b"PCM48K16\n" + pcm + struct.pack("<I", zlib.adler32(pcm))


if __name__ == "__main__":
    stream = sys.stdin.buffer.read()
    pcm = b"".join(struct.pack("<H", i * 31 % 65536) for i in range(9600))
    assert stream.endswith(packet(pcm))
    rest = [struct.pack("<h", -i) * 9600 for i in range(1, 50)]
    frames = b"".join(map(packet, rest))
    expected = pcm + b"".join(rest)
    assert len(expected) == 960000
    csv = b"24,18000,18000.3,8436,2,1,1,0,0,0,0,47991\r\n"
    csv_header = b"range_step,target_hz,measured_hz,"
    for wrong_mode in (csv_header, csv[14:] + csv):
        port = Mock()
        port.read.return_value = wrong_mode
        # Model the serial port's 100 ms read timeout without waiting in real time.
        try:
            with patch("record.time.monotonic", lambda: port.read.call_count / 10):
                receive(port)
        except ProfileError as error:
            assert 30 <= port.read.call_count <= 31
            assert "CSV" in str(error) and "build/WatchHand/stm_1.elf" in str(error)
            assert "build/MicRecord/stm_1.elf" in str(error)
        else:
            raise AssertionError("Frequency test output was accepted as audio")
    with redirect_stdout(io.StringIO()):
        fmcw = b"FMCW4816\n" + packet(pcm)[9:]
        for prefix in (csv, csv_header + csv * 500):
            for frame in (fmcw, packet(pcm)):
                assert receive(io.BytesIO(prefix + frame), 0.2) == pcm
        for marker in (b"24,18000,", b"range_step,target_hz,"):
            marked = marker + pcm[len(marker):]
            frame = b"FMCW4816\n" + packet(marked)[9:]
            assert receive(io.BytesIO(frame), 0.2) == marked
        assert receive(io.BytesIO(b"partial" + fmcw * 2), 0.25) == (pcm * 2)[:24000]
        try:
            receive(io.BytesIO(packet(pcm) + fmcw), 0.4)
        except OSError as error:
            assert "profil" in str(error)
        else:
            raise AssertionError("Mixed firmware profiles in a single recording")
        assert receive(io.BytesIO(stream + frames)) == expected
        for seconds in (0.001, 0.2, 0.25, 2.5, 10.1, 31):
            audio = receive(io.BytesIO((packet(pcm) + frames) * 4), seconds)
            assert audio == (expected * 4)[:round(seconds * 48000) * 2]
        for seconds in (0, -1, float("nan"), float("inf"), 0.000001):
            try:
                receive(io.BytesIO(), seconds)
            except ValueError:
                pass
            else:
                raise AssertionError(f"Invalid duration accepted: {seconds}")
        damaged = packet(pcm)[:100] + packet(pcm)[101:]
        for gap in (damaged, b"bad header"):
            data = frames + gap + packet(pcm) + frames + packet(pcm)
            assert receive(io.BytesIO(data)) == expected
    print("MicRecord DMA -> UART -> Python: 480000 samples, recovery OK")
