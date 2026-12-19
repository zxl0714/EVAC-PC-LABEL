"""Regression checks for the Linux process and battery sampler."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "latency"))
from linux_sample import stat, watts


class SamplerTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def battery(self, name, **fields):
        path = self.root / name
        path.mkdir()
        for key, value in dict(type="Battery", status="Discharging", **fields).items():
            (path / key).write_text(str(value) + "\n")
        return path

    def test_discharge(self):
        self.assertIsNone(watts(self.root))
        self.battery("controller", scope="Device", power_now=500000)
        self.assertIsNone(watts(self.root))
        self.battery("BAT0", power_now=6400000)
        self.battery("BAT1", current_now=-200000, voltage_now=10000000)
        self.assertAlmostEqual(watts(self.root), 8.4)

    def test_missing_or_charging(self):
        bat = self.battery("BAT0", current_now=100000)
        self.assertIsNone(watts(self.root))
        (bat / "voltage_now").write_text("10000000")
        (bat / "status").write_text("Charging")
        self.assertIsNone(watts(self.root))

    def test_proc_stat(self):
        path = self.root / "stat"
        # Fields 14 and 15 are user and system CPU ticks. Field 22 is start time.
        line = "99 (GPU ) Thread) S " + " ".join(map(str, range(4, 26)))
        path.write_text(line)
        self.assertEqual(stat(self.root), (22, 29))
        path.write_text(line.replace(") S ", ") Z "))
        with self.assertRaises(ProcessLookupError):
            stat(self.root)


if __name__ == "__main__":
    unittest.main()
