import importlib.util
import io
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location("summary", Path(__file__).parents[1] / "tools/mic_range_summary.py")
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


def row(target=1000, measured=1000.2, **changes):
    data = dict(zip(module.COLUMNS, (module.TARGETS.index(target), target, measured,
                    5000, 2, 1, 1, 0, 0, 0, 0, 47991)))
    data.update(changes)
    return data


class SummaryTest(unittest.TestCase):
    def result(self, rows, target=1000):
        return next(r for r in module.summarize(rows) if r["target_hz"] == target)

    def test_pass_and_missing(self):
        rows = [row() for _ in range(15)]
        self.assertEqual(self.result(rows)["result"], "PASS")
        self.assertEqual(self.result(rows, 20000)["result"], "UNTESTED")

    def test_quiet_alias_and_transitions(self):
        self.assertEqual(self.result([row(measured=6000) for _ in range(15)])["result"], "FAIL")
        self.assertEqual(self.result([row(measured=None, status=3) for _ in range(15)])["result"], "FAIL")
        self.assertEqual(self.result([row(settled=0) for _ in range(30)])["result"], "INSUFFICIENT")
        self.assertEqual(self.result([row() for _ in range(12)] + [row(measured=None, status=3) for _ in range(3)])["result"], "PASS")

    def test_hardware_error_even_during_transition(self):
        data = [row() for _ in range(15)] + [row(settled=0, tx_dma_error=1)]
        self.assertEqual(self.result(data)["result"], "HARDWARE_ERROR")

    def test_parse_and_reject_invalid_records(self):
        header = ",".join(module.COLUMNS) + "\n"
        record = ",".join(str(v) for v in row().values()) + "\n"
        self.assertEqual(len(module.read_rows(io.StringIO("banner\n" + header + record + header + record))), 2)
        for bad in ("", header + "12,1000\n", header + record.replace("47991", "15997"),
                    header + record.replace("1000.2", "nan")):
            with self.assertRaises(ValueError):
                module.read_rows(io.StringIO(bad))


if __name__ == "__main__":
    unittest.main()
