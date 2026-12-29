import gzip
from datetime import datetime
import unittest
from unittest.mock import patch

from . import beidou as b
from . import compute as c


def whu_fixture(start, flags=True):
    rows = ["#dP test WHU", "+    1   C01", "%c M cc GPS "]
    for i in range(576):
        ts = start + c.timedelta(minutes=i*5)
        pos = f"PC01{42160:14.6f}{i*0.3:14.6f}{0:14.6f}{999999.999999:14.6f}"
        rows.extend([ts.strftime("* %Y %m %d %H %M 0.00000000"),
                     pos+("               P   P" if flags and i >= 288 else "")])
    return gzip.compress(("\n".join(rows)+"\nEOF\n").encode())


class TestBeiDou(unittest.TestCase):
    day = datetime(2026, 12, 27)

    @patch.object(b.time, "sleep")
    @patch.object(b.ftplib, "FTP")
    def test_only_transport_and_missing_file_are_soft_failures(self, ftp, sleep):
        ftp.side_effect = TimeoutError()
        with self.assertRaises(b.SourceUnavailable):
            b.fetch_whu(self.day)
        self.assertEqual(ftp.call_count, 3)
        ftp.side_effect = b.ftplib.error_perm("550 File not found")
        with self.assertRaises(b.SourceUnavailable):
            b.fetch_whu(self.day)
        for exc in (ValueError("bad archive"), b.ftplib.error_perm("530 Login incorrect")):
            ftp.side_effect = exc
            with self.assertRaises(type(exc)):
                b.fetch_whu(self.day)

    def test_week_boundary(self):
        self.assertIn("/2451/WUM0MGXNRT_20263610000", b.whu_url(self.day))
        self.assertIn("/2450/", b.whu_url(self.day-c.SLOT))
        self.assertIn("/2451/GBM0MGXRAP_2026361", b.gbm_url(self.day))

    def test_geo_and_unavailable_clocks(self):
        gfz = {"schema":"o65m.orbits.lab.v1", "watch_compatible":False, "experimental":True,
               "start_gps_s":int((self.day+c.DAY-c.EPOCH).total_seconds()),
               "sources":[], "previous_6h":{}, "states":{"G01":[]}, "coverage":{"C":0}}
        v2 = b.extend(gfz, whu_fixture)
        self.assertEqual(v2["coverage"]["C"], 1)
        self.assertEqual(v2["states"]["C01"][0][4], 1.0)
        self.assertIsNone(v2["states"]["C01"][0][6])
        self.assertEqual(v2["previous_6h"]["C"]["relative_clock_ns"]["n"], 0)
        self.assertEqual(gfz["coverage"]["C"], 0)
        with self.assertRaises(ValueError):
            b.extend(v2, whu_fixture)

    def test_require_exact_cycle_provider_and_prediction_flags(self):
        sample = whu_fixture(self.day)
        with self.assertRaises(ValueError):
            b.bds_grid(sample, self.day+c.SLOT)
        with self.assertRaises(ValueError):
            b.bds_grid(whu_fixture(self.day, False), self.day)
        with self.assertRaises(ValueError):
            c.parse(sample, self.day)
