import csv
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from tablet_results import analyze, describe


class TabletResultsTest(unittest.TestCase):
    def test_thresholds(self):
        values = describe([999999, 1000000, 6060606, 6060607])
        self.assertEqual(values["sub_ms"], 1)
        self.assertEqual(values["over_period"], 1)
        self.assertEqual(values["p50_ms"], 1.0)

    def test_validate_device_trace(self):
        with TemporaryDirectory() as d:
            folder = Path(d)
            log = folder / "log.txt"
            text = ("model=TB323FU seconds=1 frames=165 digest=abc\n"
                    "leg=0-vbc2\nframes=165 digest=abc\n"
                    "ticks=165 late=0 decode_ms sub_ms=0 over_period=0\n")
            with (folder / "0-vbc2.csv").open("w", newline="") as f:
                w = csv.writer(f)
                w.writerow(["tick", "kind", "service_ns"])
                for i in range(165):
                    w.writerow([i, 3 if i else 5, 2000000])
            log.write_text(text)
            result = analyze(folder)["profiles"]["vbc2"]
            self.assertEqual(result["modes"]["intra"]["ticks"], 1)
            self.assertEqual(result["p95_ms"], 2)
            for invalid in [text.replace("digest=abc", "digest=def", 1),
                            text.replace("sub_ms=0", "sub_ms=5"),
                            text.replace("seconds=1", "seconds=2")]:
                log.write_text(invalid)
                with self.assertRaises(ValueError):
                    analyze(folder)


if __name__ == "__main__":
    unittest.main()
