"""Two separate stages so a WHU outage never breaks the GFZ-only baseline."""
import argparse
from datetime import datetime, timedelta, timezone
import hashlib
import json
import math
import statistics
from pathlib import Path

from . import beidou, compute, fit


def cached(folder, provider, get):
    def read(epoch):
        path = folder/f"{provider}_{epoch:%Y%j%H}.gz"
        if not path.exists():
            data = get(epoch)
            tmp = path.with_suffix(".part")
            tmp.write_bytes(data)
            tmp.replace(path)
        return path.read_bytes()
    return read


def baseline(folder, now):
    folder.mkdir(exist_ok=True, parents=True)
    return compute.compute(now, cached(folder, "gfz", compute.download))


def validate_fit(series, blocks):
    if len(blocks) != 4 or len(series) != 96:
        raise ValueError("incomplete 24 h series")
    max_pos = max_clock = 0.0
    for i, row in enumerate(series):
        point, seconds = blocks[i//24], (i%24)*900
        xyzc = fit.evaluate(point, seconds)
        max_pos = max(max_pos, math.dist(xyzc[:3], row[:3]), point["holdout_m"])
        if xyzc[-1] is None or row[-1] is None:
            return "missing_clock"
        max_clock = max(max_clock, abs(xyzc[-1]-row[-1])*1000, point["holdout_ns"])
    # Research fit tolerances, not accuracy claims about the upstream or the watch.
    if max_pos > 1.0:
        return "position_fit"
    if max_clock > 10.0:
        return "clock_fit"
    return None


def quality_history(previous, current, systems):
    """Keep per-SV extrema before taking constellation aggregates."""
    stats = {}
    for i in range(72):
        old, new = previous[288+i], current[216+i]
        for system in systems:
            offsets = {}
            for sv in sorted(old.keys() & new.keys()):
                x, y = old[sv], new[sv]
                if sv[0] != system or x is None or y is None:
                    continue
                score = stats.setdefault(sv, dict(pos_m=0., clock_ns=0., samples=0))
                score["pos_m"] = max(score["pos_m"], round(math.dist(x[:3],y[:3]), 4))
                if x[3] is not None and y[3] is not None:
                    offsets[sv] = 1000 * (x[3]-y[3])
            if len(offsets) >= 3:
                common = statistics.median(offsets.values())
                for sv, offset in offsets.items():
                    score = stats[sv]
                    score["samples"] += 1
                    score["clock_ns"] = max(score["clock_ns"], round(abs(offset-common), 4))
    return stats


def gate_history(score):
    if not score or score["samples"] < 60:
        return "insufficient_history"
    if score["pos_m"] > 10:
        return "position_history"
    if score["clock_ns"] > 100:
        return "clock_history"
    return None


def build_model(orbits, folder):
    start = compute.EPOCH + timedelta(seconds=orbits["start_gps_s"]) - compute.DAY
    curves, rejected, hashes, history = {}, {}, {}, {}
    for name, source_index in [("gfz", 0), ("whu", 2)]:
        path = folder/f"{name}_{start:%Y%j%H}.gz"
        previous = folder/f"{name}_{start-compute.SLOT:%Y%j%H}.gz"
        prior = previous.read_bytes()
        if hashlib.sha256(prior).hexdigest() != orbits["sources"][source_index+1]["sha256"]:
            raise ValueError("prior source hash differs")
        history.update(quality_history(compute.parse(prior,start-compute.SLOT,product=name),
                                       compute.parse(path.read_bytes(),start,product=name),
                                       "C" if name == "whu" else "GRE"))
        result = fit.generate([path], start, name)
        hashes[name] = result["sha256"][0]
        if (hashes[name] != orbits["sources"][source_index]["sha256"]
                or result["start_gps_s"] != orbits["start_gps_s"]):
            raise ValueError("source hashes or epoch differ")
        for sv, blocks in result["fits"].items():
            if sv not in orbits["states"] or (sv.startswith("C") != (name == "whu")):
                continue
            reason = validate_fit(orbits["states"][sv], blocks) or gate_history(history.get(sv))
            if reason:
                rejected[sv] = reason
            else:
                curves[sv] = blocks
    for sv in orbits["states"].keys() - curves.keys() - rejected.keys():
        rejected[sv] = "missing_orbit"
    coverage = {sys:sum(k.startswith(sys) for k in curves) for sys in compute.SYSTEMS}
    if not all(coverage.values()):
        raise ValueError("no usable model for at least one constellation")
    # quality_history already iterates deterministically. Preserve the original
    # order so an unchanged same-epoch retry has the same R2 payload digest.
    kept_history = {sv: score for sv, score in history.items() if sv in orbits["states"]}
    return dict(schema="o65m.fit.lab.v2", experimental=True, watch_compatible=False,
                start_gps_s=orbits["start_gps_s"], interval_s=21600, segments=4,
                last_sample_s=86100, mode="prediction", source_hashes=hashes,
                coverage=coverage, previous=kept_history, rejected=dict(sorted(rejected.items())), fits=curves)


def bundle(folder, first):
    orbits = beidou.extend(first, cached(folder, "whu", beidou.fetch_whu))
    # Keep model last for exact-byte R2 range reads.
    orbits["model"] = build_model(orbits, folder)
    return orbits


def main():
    p = argparse.ArgumentParser()
    p.add_argument("stage", choices=("baseline","bundle"))
    p.add_argument("directory", type=Path)
    args = p.parse_args()
    folder = args.directory
    if args.stage == "baseline":
        result = baseline(folder, datetime.now(timezone.utc).replace(tzinfo=None))
    else:
        result = bundle(folder, json.loads((folder/"baseline.json").read_bytes()))
        print("model",result["model"]["coverage"],"excluded",result["model"]["rejected"])
        print("previous_6h",result["previous_6h"])
    payload = json.dumps(result,allow_nan=False,separators=(",",":")).encode()
    limit = (4 if args.stage == "bundle" else 2)*1024*1024
    if len(payload) > limit:
        raise ValueError(f"lab payload {len(payload)} exceeds {limit} bytes")
    if len(payload)*5 >= limit*4:
        print(f"::warning::Lab payload uses {len(payload)}/{limit} bytes")
    print(args.stage,result["start_gps_s"],result["coverage"],len(payload),
          hashlib.sha256(payload).hexdigest())
    path = folder/(args.stage+".json")
    tmp = path.with_suffix(".tmp")
    tmp.write_bytes(payload)
    tmp.replace(path)


if __name__ == "__main__":
    try:
        main()
    except beidou.SourceUnavailable as exc:
        print(f"::warning::{exc}. Keeping previous v2 snapshot.")
        raise SystemExit(75) from exc
