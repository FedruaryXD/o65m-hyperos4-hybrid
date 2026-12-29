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

    def test_eccentric_orbit_uses_degree_22(self):
        # Eccentric orbit (> 1000 km radial variation across 6 h) triggers degree 22.
        series = []
        for i in range(72):
            ang = i / 20.0
            r = 26e6 + 1.6e6 * math.sin(ang)
            series.append((r * math.cos(ang), r * math.sin(ang), 1.5e6 * math.cos(ang), 1.0 + i * 0.005))
        block = fit.segment(series)
        self.assertEqual(len(block["xyz_m"][0]), 23)
        self.assertLess(block["holdout_m"], 0.1)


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
            self.assertEqual(obj.summary()["header"], list(obj.header))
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

    def test_feedback_batch(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            for kind, name in elpo.EXPORTS.items():
                (path/name).write_bytes(fixture(kind))
            result = elpo.report("batch",path,path)
            self.assertFalse(result["provenance_verified"])
            self.assertEqual(set(result["samples"]),set(elpo.EXPORTS))
            gal = path/elpo.EXPORTS["gal"]
            gal.write_bytes(fixture("gal",411828))
            with self.assertRaisesRegex(ValueError, "mixed"):
                elpo.report("batch",path)
            gal.unlink()
            with self.assertRaisesRegex(ValueError, "missing"):
                elpo.report("batch",path)

    def test_bds_bitmap_upper_bound(self):
        # Max valid BDS SVID in 8-bit W[0] high byte is 254 (bit 53 -> C54; 0xFF is header marker).
        header = (elpo.HEADER["bds"], 1, 0, 0, (1 << 21)) + (0,) * 12  # C01 + C54
        ids = elpo.slots("bds", header)
        self.assertEqual(ids, (201, 254))
        records = tuple(((s << 24) | (411822 + 6 * i),) + (i,) * 16 for i in range(12) for s in ids)
        raw = elpo.Container("bds", header, 411822, records).encode()
        self.assertEqual(elpo.inspect(raw, "bds").encode(), raw)
        bad_header = (elpo.HEADER["bds"], 1, 0, 0, (1 << 22)) + (0,) * 12
        with self.assertRaises(ValueError):
            elpo.slots("bds", bad_header)

    def test_unmask_and_kepler_decode(self):
        svid = 1
        mask = elpo.PAYLOAD_MASK_BASE ^ (svid << 12)
        sqrt_a_raw = int(round(5153.725 * (2 ** 19)))
        e_raw = int(round(0.0025 * (2 ** 33)))
        i0_raw = int(round((55.0 / 180.0) * (2 ** 31)))
        toe_16 = 172800 // 16
        plain = [
            (svid << 24) | 411816,
            (0x0028 << 16) | ((-500) & 0x3FFF),
            (toe_16 << 16) | ((-65) & 0xFFFF),
            (400 << 16) | (12000 & 0xFFFF),
            (300 << 16) | (5000 & 0xFFFF),
            (toe_16 << 16) | (15 & 0xFFFF),
            ((-80 & 0xFFFF) << 16) | (5400 & 0xFFFF),
            0x80000000 | (210000 & 0x3FFFFF),
            0x00FF0000 | ((-22600) & 0xFFFF),
            0x10000000,
            e_raw,
            sqrt_a_raw,
            0x20000000,
            i0_raw,
            0x05000000,
            0x2000001C,
            0x00020015,
        ]
        masked = list(plain)
        for idx in range(2, 14):
            masked[idx] ^= mask
        self.assertEqual(elpo.unmask_words(tuple(masked)), tuple(plain))
        ep = elpo.decode_kepler("gps", tuple(masked))
        self.assertTrue(ep["healthy"])
        self.assertEqual(ep["toe_s"], 172800)
        self.assertAlmostEqual(ep["sqrt_a"], 5153.725, places=3)
        self.assertAlmostEqual(ep["e"], 0.0025, places=6)
        self.assertAlmostEqual(math.degrees(ep["i0"]), 55.0, places=3)
        pos = elpo.eval_kepler_ecef(ep, 0.0, "gps")
        r = math.hypot(*pos)
        self.assertTrue(26.0e6 < r < 27.2e6)

    def test_bds_decode_and_fit_comparison(self):
        svid = 206
        mask = elpo.PAYLOAD_MASK_BASE ^ (svid << 12)
        sqrt_a_raw = int(round(6493.153 * (2 ** 19)))
        e_raw = int(round(0.0029 * (2 ** 33)))
        i0_raw = int(round((55.0 / 180.0) * (2 ** 31)))
        toe_32 = 172800 // 32
        dn_raw = 3352
        cuc_raw, cus_raw, crs_raw = 14925, 2948, 13561
        cic_raw, cis_raw, crc_raw = 676, 378, 13637
        af0_raw, af1_raw = 2796394, 2017
        plain = [
            (svid << 24) | 411816,
            0x0A000000 | ((dn_raw & 0xFFFF) << 4) | ((cuc_raw >> 14) & 0xF),
            ((cuc_raw & 0x3FFF) << 18) | (cus_raw & 0x3FFFF),
            ((af0_raw & 0xFFFFFF) << 8) | ((af1_raw >> 14) & 0xFF),
            ((af1_raw & 0x3FFF) << 18) | (crs_raw & 0x3FFFF),
            ((cic_raw & 0x3FFFF) << 4) | ((cis_raw >> 14) & 0xF),
            ((cis_raw & 0x3FFF) << 18) | (crc_raw & 0x3FFFF),
            0x80000000 | (toe_32 << 16) | (1449 & 0x3FFF),
            0x00FF0000 | ((-6727) & 0xFFFF),
            0x10000000,
            e_raw,
            sqrt_a_raw,
            0x20000000,
            i0_raw,
            0x05000000,
            0x00135C1C,
            (toe_32 << 16),
        ]
        masked = list(plain)
        for idx in range(2, 14):
            masked[idx] ^= mask
        ep = elpo.decode_kepler("bds", tuple(masked))
        self.assertTrue(ep["healthy"])
        self.assertEqual(ep["toe_s"], 172800)
        self.assertAlmostEqual(ep["cuc"], cuc_raw * (2 ** -31), places=12)
        self.assertAlmostEqual(ep["crc"], crc_raw * (2 ** -6), places=6)
        self.assertAlmostEqual(ep["af1"], af1_raw * (2 ** -50), places=18)
        header = (elpo.HEADER["bds"], 1 << 5, 0, 0, 0) + (0,) * 12
        rows = []
        for seg in range(12):
            r = list(masked)
            r[0] = (svid << 24) | (411816 + 6 * seg)
            rows.append(tuple(r))
        container = elpo.Container("bds", header, 411816, tuple(rows))
        series = [(*elpo.eval_kepler_ecef(ep, i * 300.0, "bds"), 0.0) for i in range(73)]
        fit_data = {
            "schema": "o65m.fit.lab.v1",
            "start_gps_s": 411816 * 3600,
            "interval_s": 21600,
            "fits": {"C06": [fit.segment(series)]},
        }
        cmp_res = elpo.audit_against_fit(container, fit_data)
        self.assertEqual(cmp_res["matched_svs"], 1)
        self.assertLess(cmp_res["max_m"], 0.05)

    def test_encode_kepler_roundtrip_all_constellations(self):
        from . import elpo_encode
        cases = [
            ("gps", 2, 5153.65, 0.0061, 0.96, 2.367e-4, 6.36e-12),
            ("gps", 65, 5050.52, 0.0012, 1.13, -6.35e-6, -2.27e-13),
            ("gal", 102, 5440.61, 0.00028, 0.97, 9.2296e-5, 2.487e-12),
            ("bds", 206, 6493.15, 0.0029, 0.96, 3.255e-4, 1.79e-12),
        ]
        for kind, svid, sqa, ecc, inc, af0, af1 in cases:
            ep = {
                "svid": svid, "gps_hour": 411816, "healthy": True,
                "toe_s": 172800, "toc_s": 172800,
                "sqrt_a": sqa, "e": ecc, "i0": inc, "om0": 1.1, "w": -0.7, "m0": 0.45,
                "dn": 4.2e-9, "idot": -2.1e-10, "omdot": -8.1e-9,
                "cuc": 1.4e-6, "cus": -2.3e-6, "crc": 245.5, "crs": -31.25,
                "cic": 3.5e-8, "cis": -4.1e-8, "af0": af0, "af1": af1,
            }
            words = elpo.encode_kepler(kind, ep, seg_idx=3)
            dec = elpo.decode_kepler(kind, words)
            self.assertTrue(dec["healthy"])
            self.assertEqual(dec["svid"], svid)
            self.assertEqual(dec["toe_s"], 172800)
            self.assertAlmostEqual(dec["af0"], af0, delta=5e-9)
            self.assertAlmostEqual(dec["af1"], af1, delta=5e-13)
            p_orig = elpo.eval_kepler_ecef(ep, 7200.0, kind)
            p_dec = elpo.eval_kepler_ecef(dec, 7200.0, kind)
            self.assertLess(math.dist(p_orig, p_dec), 0.1)
            # GLONASS FDMA channel nibble check (R01 -> k=+1 -> nibble 9).
            if kind == "gps" and svid == 65:
                self.assertEqual((words[16] >> 12) & 0xF, 9)
            # Unhealthy record roundtrip.
            bad = elpo.encode_kepler(kind, {"svid": svid, "gps_hour": 411816, "healthy": False}, seg_idx=3)
            self.assertFalse(elpo.decode_kepler(kind, bad)["healthy"])

        # Synthetic SP3 -> fit_kepler_6h -> build_container_from_sp3 end-to-end (GPS + GAL + BDS).
        first_hour = 411816
        t0 = first_hour * 3600.0
        sp3_synth = {}
        for kind, key, svid, sqa, ecc, inc in [
            ("gps", "G02", 2, 5153.65, 0.0061, 0.96),
            ("gps", "R01", 65, 5050.52, 0.0012, 1.13),
            ("gal", "E02", 102, 5440.61, 0.00028, 0.97),
            ("bds", "C01", 201, 6493.45, 0.0004, 0.0095),
            ("bds", "C06", 206, 6493.15, 0.0029, 0.96),
        ]:
            ref_ep = {
                "sqrt_a": sqa, "e": ecc, "i0": inc, "om0": 1.1, "w": -0.7, "m0": 0.45,
                "dn": 4.2e-9, "idot": -2.1e-10, "omdot": 0.0 if inc < 0.15 else -8.1e-9,
                "cuc": 1.4e-6, "cus": -2.3e-6, "crc": 245.5, "crs": -31.25,
                "cic": 3.5e-8, "cis": -4.1e-8, "toe_s": (first_hour * 3600) % 604800,
            }
            samps = []
            for step in range(0, 73):
                tk = step * 300.0
                x, y, z = elpo.eval_kepler_ecef(ref_ep, tk, kind)
                clk = 1.25e-4 + 3.5e-12 * tk
                samps.append((t0 + tk, x, y, z, clk))
            sp3_synth[key] = samps

        for kind in ("gps", "gal", "bds"):
            container, stats = elpo_encode.build_container_from_sp3(
                sp3_synth, kind, first_hour, propagate_72h=False
            )
            self.assertEqual(container.first_hour, first_hour)
            self.assertLess(stats["sp3_audit"]["pos_max_m"], 0.5)
            self.assertLess(stats["sp3_audit"]["clk_max_ns"], 2.0)

    def test_empty_slot_wire_layout(self):
        for kind, svid, tail in [
            ("gps", 6, 0x6000001C), ("gps", 68, 0x4000001C),
            ("gal", 104, 0x4000001C), ("bds", 207, 0x5C1C),
        ]:
            for i in range(12):
                with self.subTest(kind=kind, svid=svid, segment=i):
                    gh = 411816 + 6 * i
                    ep = {"svid": svid, "gps_hour": gh, "healthy": False}
                    row = elpo.encode_kepler(kind, ep, seg_idx=i)
                    expected = [0] * 17
                    expected[0] = svid << 24 | gh
                    expected[8] = i << 24
                    aux = 0xFFFF0000 if i < 4 else 0
                    if kind == "bds":
                        expected[1] = 0x0A000000
                        expected[5] = 1 << 22
                        expected[15] = aux | tail
                    else:
                        expected[1] = 0x00280000
                        expected[15] = tail
                        expected[16] = aux | 0x15
                    self.assertEqual(elpo.unmask_words(row), tuple(expected))
                    decoded = elpo.decode_kepler(kind, row)
                    self.assertFalse(decoded["healthy"])
                    self.assertEqual(decoded["seg_idx"], i)
                    self.assertEqual(elpo.encode_kepler(kind, decoded), row)
                    if svid == 68:
                        self.assertIsNone(decoded["glonass_channel"])

    def test_stock_tail_metadata_survives_orbit_edits(self):
        orbit = dict(gps_hour=411828, sqrt_a=5153.7, e=0.001, i0=1.0, w=0.2,
                     m0=-0.6, om0=0.3, af0=-0.0003, af1=-2.3e-12)
        for kind, svid, w15, w16 in [
            ("gps", 3, 0x2000001C, 0x03020015),
            ("gps", 65, 0x1C, 0xFFFF4015),
            ("gal", 103, None, 0xA4000015),
            ("bds", 209, 0x2002581C, None),
        ]:
            row = elpo.encode_kepler(kind, dict(orbit, svid=svid), seg_idx=2, w15=w15, w16=w16)
            ep = elpo.decode_kepler(kind, row)
            self.assertTrue(ep["healthy"])
            self.assertEqual(elpo.encode_kepler(kind, ep), row)
            changed = elpo.encode_kepler(kind, dict(ep, m0=0.25))
            self.assertEqual([j for j in range(17) if changed[j] != row[j]], [9])
            plain = list(elpo.unmask_words(row))
            if kind == "bds":
                plain[5] |= 1 << 22
            else:
                plain[15] |= 1 << 30
            self.assertFalse(elpo.decode_kepler(kind, elpo.mask_words(plain))["healthy"])
            if svid == 65:
                self.assertEqual(ep["glonass_channel"], -4)
                for channel in range(-7, 7):
                    updated = elpo.encode_kepler(kind, ep, glonass_channel=channel)
                    self.assertEqual(updated[16], 0xFFFF0015 | ((channel + 8) << 12))
                with self.assertRaises(ValueError):
                    elpo.encode_kepler(kind, ep, glonass_channel=7)
            if kind == "gal":
                drift = elpo.encode_kepler(kind, dict(ep, af1=0.0))
                self.assertEqual(drift[15], 0x1C)
                self.assertEqual(drift[16], w16)

    def test_trailing_clock_outage(self):
        from . import elpo_encode
        start = 411828 * 3600
        def sample(t, c):
            return (start + t, 1, 2, 3, c)
        history = [sample(t, 0.0009415 - 1.46e-12 * t) for t in range(-21600, 0, 300)]
        outage = [sample(t, None) for t in (0, 21600, 259200)]
        original = [sample(-22200, None), sample(-21900, -0.00094)] + history + outage
        extended = elpo_encode._extend_clocks(original)
        self.assertEqual(extended[:-3], original[:-3])
        self.assertEqual(original[-3:], outage)
        self.assertAlmostEqual(extended[-3][4], 0.0009415, places=14)
        self.assertAlmostEqual(extended[-2][4], 0.0009415 - 1.46e-12 * 21600, places=14)
        self.assertIsNone(extended[-1][4])
        gap = history[:-2] + [sample(-600, None)] + history[-1:]
        for insufficient in (outage, history[:10] + outage, gap + outage):
            self.assertEqual(elpo_encode._extend_clocks(insufficient), insufficient)

    def test_bds_clock_outage_end_to_end(self):
        from . import elpo_encode
        gh = 411828
        orbit = dict(sqrt_a=5282.7, e=0.0006, i0=0.94, w=0.87, m0=-2.06, om0=-2.83,
                     idot=0.0, omdot=-7e-9, toe_s=gh * 3600 % 604800)
        series = [(gh * 3600 + t, *elpo.eval_kepler_ecef(orbit, t, "bds"),
                   0.0009415 - 1.46e-12 * t if t < 0 else None)
                  for t in range(-21600, 21601, 300)]
        product, stats = elpo_encode.build_container_from_sp3({"C34": series}, "bds", gh)
        self.assertEqual(stats["extended_sp3_clock_svids"], [234])
        self.assertEqual(stats["sp3_audit"]["clk_samples"], 0)
        for i, row in enumerate(product.rows):
            ep = elpo.decode_kepler("bds", row)
            self.assertTrue(ep["healthy"])
            self.assertEqual(ep["toe_s"], (gh * 3600 + i * 21600) % 604800)
            self.assertAlmostEqual(ep["af0"], 0.0009415 - 1.46e-12 * i * 21600, delta=6e-11)
            self.assertAlmostEqual(ep["af1"], -1.46e-12, delta=5e-16)
        no_prediction, _ = elpo_encode.build_container_from_sp3(
            {"C34": series}, "bds", gh, propagate_72h=False)
        self.assertFalse(elpo.decode_kepler("bds", no_prediction.rows[0])["healthy"])

    def test_overlap_uses_sv_and_hour_including_checksum(self):
        from . import audit_stock
        def batch(first_hour, svs):
            rows = []
            for i in range(12):
                for sv in svs:
                    ep = dict(svid=sv, gps_hour=first_hour + 6*i, sqrt_a=5440.0, e=0.0004,
                              i0=0.97, w=0.8, m0=1.1, om0=0.2)
                    rows.append(elpo.encode_kepler("gal", ep, seg_idx=i))
            return {"gal": elpo.Container("gal", elpo.build_header("gal", svs), first_hour, rows)}
        left = batch(411816, [102, 103])
        result = audit_stock.compare(left, batch(411828, [103, 104]))["E"]
        self.assertEqual(result["records"], 10)
        self.assertEqual(result["stock_reencoded"], 10)
        self.assertEqual(result["overall"]["n"], 720)
        self.assertEqual(result["overall"]["pos_m"], [0, 0, 0])
        self.assertEqual(result["differing_words"], [0]*8 + [10] + [0]*8 + [10])
        self.assertEqual(result["xor_or"][8], "0e000000")
        with self.assertRaisesRegex(ValueError, "no common"):
            audit_stock.compare(left, batch(411888, [103]))

    def test_clockless_slots_and_galileo_fit_screen(self):
        from . import elpo_encode
        gh = 411828
        orbit = dict(sqrt_a=5289.0, e=0.17, i0=0.85, w=-2.8, m0=-0.36, om0=1.1,
                     idot=0.0, omdot=-8e-9, toe_s=gh * 3600 % 604800)
        good = [(gh * 3600 + t, *elpo.eval_kepler_ecef(orbit, t, "gal"), 0.0)
                for t in range(0, 21601, 300)]
        bad = list(good)
        t, x, y, z, c = bad[31]
        bad[31] = (t, x + 80.0, y, z, c)  # skipped by the fitter's decimation
        inputs = {"E14": good, "E18": bad, "E02": [(*pt[:4], None) for pt in good]}
        product, stats = elpo_encode.build_container_from_sp3(inputs, "gal", gh, propagate_72h=False)
        self.assertEqual(elpo.slots("gal", product.header), (102, 114))
        self.assertFalse(elpo.decode_kepler("gal", product.rows[0])["healthy"])
        self.assertTrue(elpo.decode_kepler("gal", product.rows[1])["healthy"])
        self.assertEqual(stats["healthy_segments"], 1)
        self.assertEqual(stats["unhealthy_segments"], 23)
        self.assertGreater(stats["excluded_fit_peak_m"]["118"], 75)
        self.assertLess(stats["sp3_audit"]["pos_max_m"], 1)
        with self.assertRaisesRegex(ValueError, "fit screen"):
            elpo_encode.build_container_from_sp3({"E18": bad}, "gal", gh, propagate_72h=False)
        explicit, _ = elpo_encode.build_container_from_sp3(
            inputs, "gal", gh, svids=[118], propagate_72h=False)
        self.assertEqual(elpo.slots("gal", explicit.header), (118,))
