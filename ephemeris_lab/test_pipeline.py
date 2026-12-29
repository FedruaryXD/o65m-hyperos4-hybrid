import tempfile
import unittest
from datetime import datetime
from pathlib import Path
from unittest.mock import patch

from . import compute, pipeline
from .test_beidou import whu_fixture


def sample(start, whu):
    import gzip
    raw = gzip.decompress(whu_fixture(start)).decode().splitlines()
    tags = ["C01","C02","C03","C04"] if whu else ["G01","G02","G03","E01","E02","E03","R01","R02","R03"]
    raw[0] = "#dP test " + ("WHU" if whu else "GFZ")
    raw[1] = f"+  {len(tags):3}   " + "".join(tags)
    rows = []
    n = 0
    for line in raw:
        if not line.startswith("P"):
            rows.append(line)
            continue
        for tag in tags:
            clock = 999999.999999 if tag == "C03" and n >= 288 else 4.0
            rows.append(f"P{tag}{26000:14.6f}{(n+start.hour*12)*30:14.6f}{0:14.6f}{clock:14.6f}"+line[60:])
        n += 1
    return gzip.compress(("\n".join(rows)+"\n").encode())


class TestPipeline(unittest.TestCase):
    def test_two_stages_and_exact_provenance(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with patch.object(compute,"download",lambda t: sample(t,False)), \
                 patch.object(pipeline.beidou,"fetch_whu",lambda t: sample(t,True)):
                base = pipeline.baseline(root,datetime(2026,12,29,6))
                result = pipeline.bundle(root,base)
            self.assertNotIn("model",base)
            model = result["model"]
            # Preserve GFZ then WHU order for byte-identical same-epoch retries.
            self.assertEqual(list(model["previous"]), sorted(result["states"],key=lambda k: ("GREC".index(k[0]),k)))
            self.assertEqual(result["coverage"]["C"],4)
            self.assertEqual(model["coverage"]["C"],3)
            self.assertEqual(model["rejected"],{"C03":"missing_clock"})
            self.assertEqual(result["start_gps_s"],model["start_gps_s"])
            self.assertEqual(model["source_hashes"]["gfz"],base["sources"][0]["sha256"])
            base["sources"][1]["sha256"] = "a"*64
            with self.assertRaises(ValueError):
                pipeline.bundle(root,base)

    def test_bias_and_outlier(self):
        old = {f"C0{i}": (1,2,3,0.0) for i in range(4)}
        new = dict.fromkeys(old,(1,2,3,1.0))
        new["C03"] = (1,2,3,1.2)
        score = pipeline.quality_history([old]*576,[new]*576,"C")
        self.assertIsNone(pipeline.gate_history(score["C00"]))
        self.assertEqual(pipeline.gate_history(score["C03"]),"clock_history")
        self.assertEqual(pipeline.gate_history(None),"insufficient_history")
