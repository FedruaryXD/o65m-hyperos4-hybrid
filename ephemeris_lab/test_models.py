from datetime import datetime
import math
from pathlib import Path
import tempfile
import unittest
from . import fit, elpo
from .test_beidou import whu_fixture


class OrbitModel(unittest.TestCase):
    def test_cartesian_fit_and_no_out_of_span_use(self):
        series = [(26e6*math.cos(i/24), 26e6*math.sin(i/24), i*1e3, 2+i/100) for i in range(73)]
        block = fit.segment(series)
        self.assertLess(block["holdout_m"], 0.01)
        self.assertLess(math.dist(fit.evaluate(block,300),series[1]),0.01)
        series[5] = (*series[5][:3],None)
        block = fit.segment(series[:-1])
        self.assertIsNone(fit.evaluate(block,21300)[3])
        for sec in (-1,21301):
            with self.assertRaises(ValueError):
                fit.evaluate(block,sec)

    def test_use_prediction_half_not_observation_half(self):
        start = datetime(2026,12,27)
        with tempfile.TemporaryDirectory() as tmp:
            f = Path(tmp)/"sample.gz"
            f.write_bytes(whu_fixture(start))
            data = fit.generate([f],start,"whu")
            self.assertFalse(data["watch_compatible"])
            self.assertEqual(len(data["fits"]["C01"]),4)
            self.assertAlmostEqual(fit.evaluate(data["fits"]["C01"][0],0)[1],86400)
            with self.assertRaises(ValueError):
                fit.generate([f],start,"gbm")

    def test_holdout_independent(self):
        rows = [(42164000, t, 3, 1.0) for t in range(73)]
        a = fit.segment(rows)
        rows[11] = (42164005, 11, 3, 1.0)
        b = fit.segment(rows)
        self.assertEqual(a["xyz_m"],b["xyz_m"])
        self.assertAlmostEqual(b["holdout_m"],5)


def fixture(kind, hour=411822):
    header = ()
    if kind != "gps":
        header = (elpo.HEADER[kind],3,0,0,1)+(0,)*12
    ids = elpo.slots(kind,header)
    records = tuple(((s<<24) | (hour+6*i),)+(i,)*16 for i in range(12) for s in ids)
    return elpo.Container(kind,header,hour,records).encode()


class ELPO(unittest.TestCase):
    def test_roundtrip_and_epoch_lock(self):
        for name in ("gps","bds","gal"):
            original = fixture(name)
            obj = elpo.inspect(original,name)
            self.assertEqual(obj.encode(),original)
            self.assertFalse(obj.summary()["payload_verified"])
            self.assertEqual(sum(elpo.compare(obj,obj)["word_mismatches"]),0)
            later = elpo.inspect(fixture(name,411828),name)
            with self.assertRaises(ValueError):
                elpo.compare(obj,later)

    def test_reject_mixed_or_corrupt_input(self):
        data = fixture("bds")
        with self.assertRaises(ValueError):
            elpo.inspect(data,"gal")
        for bad in (data[:-1], data[:-72], data[:144]+data[72:144]+data[216:],
                    data[:144]+data[360:432]+data[216:360]+data[144:216]+data[432:],
                    data[:751]+bytes([data[751]^1])+data[752:]):
            with self.assertRaises(ValueError):
                elpo.inspect(bad,"bds")

    def test_partial_overlap_and_missing_slots(self):
        obj = elpo.inspect(fixture("bds"),"bds")
        rows = [[1,2,3,4,5,6,None]]*24 + [[1,2,3,4,5,6,0]]*72
        data = dict(schema="o65m.orbits.lab.v2",step_s=900,
                    start_gps_s=(obj.first_hour-6)*3600,states={"C01":rows})
        view = elpo.audit_coverage(obj,data)
        self.assertEqual(view["overlap_hours"],18)
        self.assertEqual(view["missing"],["C02","C33"])
        self.assertEqual(view["missing_clock"],[])
        data["start_gps_s"] -= 18*3600
        with self.assertRaises(ValueError):
            elpo.audit_coverage(obj,data)
