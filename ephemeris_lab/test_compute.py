import gzip
import unittest
from datetime import datetime, timedelta
from urllib.error import HTTPError

from ephemeris_lab import compute as c


def fixture(start, n=576, prediction_error=0):
    rows = ["#cP test GFZ", "+    1   G02", "%c M cc GPS "]
    for i in range(n):
        t = start + timedelta(minutes=5*i)
        rows.extend([t.strftime("* %Y %m %d %H %M 0.00000000"),
                     f"PG02{26000+(prediction_error if i >= 288 else 0):14.6f}"
                     f"{i*300*0.1:14.6f}{0:14.6f}{999999.999999:14.6f}"])
    return gzip.compress(("\n".join(rows)+"\nEOF\n").encode("ascii"))


class TestCompute(unittest.TestCase):
    now = datetime(2026, 12, 29, 6)

    def test_units_missing_clock_and_previous_cycle(self):
        def fetch(start):
            if start == self.now-c.DAY:
                raise HTTPError("", 404, "", {}, None)
            return fixture(start, prediction_error=0.01 if start.hour == 18 else 0)
        data = c.compute(self.now, fetch)
        self.assertFalse(data["watch_compatible"])
        self.assertEqual(data["coverage"], dict(G=1, R=0, E=0, C=0))
        self.assertEqual(len(data["states"]["G02"]), 96)
        self.assertEqual(data["states"]["G02"][0], [26000000, 8640000, 0, 0, 100, 0, None])
        self.assertEqual(data["previous_6h"]["G"]["relative_clock_ns"], {"n": 0})
        self.assertEqual(data["previous_6h"]["G"]["position_m"]["n"], 72)
        self.assertAlmostEqual(data["previous_6h"]["G"]["position_m"]["max"],
                               c.math.hypot(2160000, 10), places=3)

    def test_reject_wrong_epoch_truncation_non_finite_and_duplicate(self):
        b = fixture(self.now)
        bad = gzip.decompress(b)
        p = bad.splitlines()[3]
        for data in [fixture(self.now, 575), fixture(self.now-c.SLOT),
                     gzip.compress(bad.replace(p, p+b"\n"+p, 1)),
                     gzip.compress(bad.replace(p, b"PG02           nan"+p[18:], 1)),
                     gzip.compress(bad.replace(p+b"\n", b"", 1)),
                     gzip.compress(bad.replace(b" GPS ", b" UTC "))]:
            with self.assertRaises(ValueError):
                c.parse(data, self.now)

    def test_no_stale_fallback(self):
        def missing(start):
            raise HTTPError("", 404, "", {}, None)
        with self.assertRaises(RuntimeError):
            c.compute(self.now, missing)
