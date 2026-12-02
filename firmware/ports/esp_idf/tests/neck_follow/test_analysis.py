import csv
import tempfile
import unittest
from pathlib import Path

from run import analyze


def sweep(stuck=False):
    lines = ["neck-hil: read t=0,200,400 raw=460,640"]
    for leg, target in enumerate((669, 640)):
        start = leg * 400000 + 1000
        lines.append(
            f"neck-hil: goal t={start},{start + 500} rad=0.0,-0.1 raw=460,{target} ms=200 ok=1"
        )
        for i in range(1, 11):
            begin = start + i * 34000
            lines.append(
                f"neck-hil: read t={begin},{begin + 200},{begin + 400} raw=460,{640 if stuck else target}"
            )
    return "\n".join(lines)


class Tracking(unittest.TestCase):
    def test_serial_measurement(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "tracking.csv"
            analyze(sweep(), path)
            with path.open() as f:
                rows = list(csv.DictReader(f))
            self.assertEqual(len(rows), 20)
            self.assertEqual(rows[0]["pitch_raw"], "669")
            self.assertLess(float(rows[0]["reference_error_rad"]), 0)
            self.assertEqual(float(rows[-1]["goal_error_rad"]), 0)

    def test_unmoving_encoder_fails_with_report(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "tracking.csv"
            with self.assertRaisesRegex(ValueError, "endpoint"):
                analyze(sweep(stuck=True), path)
            self.assertTrue(path.is_file())


if __name__ == "__main__":
    unittest.main()
