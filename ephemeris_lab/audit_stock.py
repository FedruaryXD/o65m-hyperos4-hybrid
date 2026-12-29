"""Offline cross-epoch comparison of a feedback export and a lab ELPO batch."""
import argparse
from collections import defaultdict
from datetime import datetime, timedelta
import hashlib
import json
import math
from pathlib import Path
import struct

from . import elpo, elpo_encode
from .pipeline import WATCH_FILENAMES


def words(row):
    # inspect() already verified the on-disk XOR and lossless reserialization.
    return struct.unpack("<18I", elpo.pack(row))


def index(products):
    if len({c.first_hour for c in products.values()}) != 1:
        raise ValueError("mixed first_hour within batch")
    return {(elpo._svid_to_rinex(k, row[0] >> 24), row[0] & 0xffffff): row
            for k, c in products.items() for row in c.rows}


def quantiles(values):
    v = sorted(values)
    return [round(v[i], 3) for i in (len(v) // 2, int(len(v) * .95), -1)] if v else []


def metrics(samples):
    return dict(n=len(samples), pos_m=quantiles(p for p, c in samples),
                clock_ns=quantiles(c for p, c in samples))


def compare_system(left, right, system):
    kind = {"E": "gal", "C": "bds"}.get(system, "gps")
    keys = sorted(key for key in left.keys() & right.keys() if key[0][0] == system)
    counts, masks = [0] * 18, [0] * 18
    samples, by_hour, by_sv = [], defaultdict(list), defaultdict(list)
    exact = 0
    for sv, hour in keys:
        a, b = left[sv, hour], right[sv, hour]
        raw = [x ^ y for x, y in zip(words(a), words(b))]
        plain = [x ^ y for x, y in zip(words(elpo.unmask_words(a)), words(elpo.unmask_words(b)))]
        if raw != plain:
            raise ValueError(f"unexpected mask or checksum delta at {sv} {hour}")
        for j, delta in enumerate(raw):
            counts[j] += int(delta != 0)
            masks[j] |= delta
        p, q = elpo.decode_kepler(kind, a), elpo.decode_kepler(kind, b)
        exact += int(elpo.encode_kepler(kind, p) == a)
        if not (p["healthy"] and q["healthy"]):
            continue
        for ep in (p, q):
            if ep["toe_s"] != hour * 3600 % 604800 or ep.get("toc_s", ep["toe_s"]) != ep["toe_s"]:
                raise ValueError(f"unexpected reference epoch at {sv} {hour}")
        for t in range(0, 21600, 300):
            distance = math.dist(elpo.eval_kepler_ecef(p, t, kind), elpo.eval_kepler_ecef(q, t, kind))
            clock = abs((p["af0"] + p["af1"] * t) - (q["af0"] + q["af1"] * t)) * 1e9
            pair = (distance, clock)
            samples.append(pair)
            by_hour[hour].append(pair)
            by_sv[sv].append(pair)
    return dict(records=len(keys), stock_reencoded=exact, differing_words=counts,
                xor_or=[f"{m:08x}" for m in masks], overall=metrics(samples),
                by_hour={h: metrics(v) for h, v in by_hour.items()},
                by_sv={s: metrics(v) for s, v in by_sv.items()})


def compare(stock, lab):
    left, right = index(stock), index(lab)
    if not left.keys() & right.keys():
        raise ValueError("no common SV and epoch")
    return {s: compare_system(left, right, s) for s in "GREC"}


def audit(stock_dir, lab_dir, replay=None):
    stock = {k: elpo.read_sample(stock_dir / f, k) for k, f in elpo.EXPORTS.items()}
    lab = {k: elpo.read_sample(lab_dir / f, k) for k, f in WATCH_FILENAMES.items()}
    manifest = json.loads((lab_dir / "manifest.json").read_bytes())
    hour = manifest["first_hour"]
    for k, c in lab.items():
        if c.first_hour != hour or c.summary()["sha256"] != manifest["files"][k]["sha256"]:
            raise ValueError(f"lab manifest mismatch for {k}")
    report = {"supplied": compare(stock, lab)}
    for name, products in (("stock", stock), ("lab", lab)):
        report[name] = {k: dict(c.summary(), header_hex=[f"{w:08x}" for w in words(c.header)]
                                if c.header else [], continuity=elpo.audit_continuity(c))
                        for k, c in products.items()}
    if replay:
        cycle = datetime(1980, 1, 6) + timedelta(hours=hour - 24)
        sp3 = {}
        for provider, systems in (("gfz", "GRE"), ("whu", "C")):
            path = replay / f"{provider}_{cycle:%Y%j%H}.gz"
            if hashlib.sha256(path.read_bytes()).hexdigest() != manifest["sources"][provider]:
                raise ValueError(f"source mismatch for {provider}")
            sp3.update({sv: data for sv, data in elpo.parse_sp3(path).items() if sv[0] in systems})
        rebuilt = {}
        report["replay"] = {}
        for k in lab:
            rebuilt[k], stats = elpo_encode.build_container_from_sp3(sp3, k, hour)
            report["replay"][k] = dict(stats, supplied_sp3=elpo.audit_against_sp3(lab[k], sp3))
        report["regenerated"] = compare(stock, rebuilt)
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stock", type=Path)
    parser.add_argument("lab", type=Path)
    parser.add_argument("--replay", type=Path, help="cached GFZ/WHU source directory")
    args = parser.parse_args()
    print(json.dumps(audit(args.stock, args.lab, args.replay), indent=2))
