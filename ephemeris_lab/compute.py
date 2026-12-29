"""Research only. Convert GFZ ultra-rapid SP3 to 15 min ECEF state vectors.
Produces no ELPO and accepts no device identifiers or location data.
"""
import argparse
from datetime import datetime, timedelta, timezone
import gzip
import hashlib
import io
import json
import math
import re
import statistics
import urllib.error
import urllib.request

ROOT = "https://isdc-data.gfz.de/gnss/products/ultra"
EPOCH = datetime(1980, 1, 6)
DAY = timedelta(days=1)
SLOT = timedelta(hours=6)
LIMIT = 8 * 1024 * 1024
SYSTEMS = "GREC"


def source(start):
    week = (start - EPOCH).days // 7
    return f"{ROOT}/w{week}/GFZ0OPSULT_{start:%Y%j%H}00_02D_05M_ORB.SP3.gz"


def download(start):
    with urllib.request.urlopen(source(start), timeout=35) as response:
        data = response.read(LIMIT + 1)
    if len(data) > LIMIT:
        raise ValueError("oversized SP3 archive")
    return data


def parse(data, start, *, product="gfz"):
    if product not in {"gfz", "whu", "gbm"}:
        raise ValueError("unrecognized product")
    provider = "WHU" if product == "whu" else "GFZ"
    expected = 289 if product == "gbm" else 576
    with gzip.GzipFile(fileobj=io.BytesIO(data)) as f:
        raw = f.read(LIMIT + 1)
    if len(raw) > LIMIT:
        raise ValueError("oversized SP3 expansion")
    rows = raw.decode("ascii").splitlines()
    if (not rows or not rows[0].startswith(("#cP", "#dP")) or not rows[0].rstrip().endswith(provider)
            or rows[-1].strip() != "EOF" or not any(r.startswith("%c ") and " GPS " in r for r in rows)):
        raise ValueError("unexpected SP3 header, time system or trailer")
    declared = next((int(r[3:6]) for r in rows if r.startswith("+ ") and r[3:6].strip()), 0)
    grid = []
    for line in rows:
        if line.startswith("*"):
            parts = line[1:].split()
            if len(parts) != 6 or float(parts[5]) != 0:
                raise ValueError("bad epoch")
            ts = datetime(*map(int, parts[:5]))
            if ts != start + timedelta(minutes=5 * len(grid)):
                raise ValueError("non-contiguous SP3 or wrong cycle")
            grid.append({})
        elif line.startswith("P"):
            sv = line[1:4]
            if not grid or not re.fullmatch("[GRECJ][0-9]{2}" if product == "gbm" else "[GREC][0-9]{2}", sv) or sv in grid[-1] or len(line) < 60:
                raise ValueError("bad satellite record")
            if product == "whu" and sv.startswith("C"):
                predicted = len(grid) > 288
                if (line[79:80] == "P") != predicted or (line[75:76] == "P") != predicted:
                    raise ValueError("wrong BDS orbit/clock prediction flags")
            x, y, z, clk = (float(line[i:i+14]) for i in (4, 18, 32, 46))
            if not all(map(math.isfinite, (x, y, z, clk))):
                raise ValueError("non-finite state")
            if x == y == z == 0:
                grid[-1][sv] = None  # unavailable orbit
                continue
            if not 19000 < math.hypot(x, y, z) < (47000 if sv.startswith("J") else 45000):
                raise ValueError("invalid orbital radius")
            grid[-1][sv] = (x*1000, y*1000, z*1000, None if abs(clk) >= 999999 else clk)
    if not declared or any(len(row) != declared or row.keys() != grid[0].keys() for row in grid):
        raise ValueError("incomplete satellite roster")
    if len(grid) != expected:
        raise ValueError("incomplete SP3 time grid")
    return grid


def states(grid, system="G"):
    # The second day is the prediction half. Use a centered fourth-order
    # derivative on the full grid, including the observed samples at the seam.
    out = {}
    for sv in sorted(grid[288]):
        series = [row.get(sv) for row in grid]
        if not all(series[286:]):
            continue
        values = []
        for i in range(288, 576, 3):
            a, b, c, d, e = series[i-2:i+3]
            vel = [round((a[k]-8*b[k]+8*d[k]-e[k])/3600, 6) for k in range(3)]
            # BeiDou GEOs can be nearly stationary in the Earth-fixed frame.
            min_speed = 0 if sv.startswith("C") and math.hypot(*c[:3]) > 4e7 else 10
            if not min_speed < math.hypot(*vel) < 6000:
                raise ValueError(f"implausible velocity for {sv}")
            values.append([*(round(v, 3) for v in c[:3]), *vel, c[3]])
        out[sv] = values
    if not any(s.startswith(system) for s in out):
        raise ValueError("no continuous target series")
    return out


def metrics(values):
    return {"n": len(values), "median": round(statistics.median(values), 4),
            "max": round(max(values), 4)} if values else {"n": 0}


def residuals(previous, current, sys):
    orbit, clock = [], []
    for old, new in zip(previous, current, strict=True):
        offsets = []
        for sv in old.keys() & new.keys():
            a, b = old[sv], new[sv]
            if not sv.startswith(sys) or not a or not b:
                continue
            orbit.append(math.dist(a[:3], b[:3]))
            if a[3] is not None and b[3] is not None:
                offsets.append((a[3]-b[3])*1000)
        if len(offsets) >= 3:
            bias = statistics.median(offsets)
            clock.extend(abs(v-bias) for v in offsets)
    return {"position_m": metrics(orbit), "relative_clock_ns": metrics(clock)}


def compare(previous, current, systems=SYSTEMS):
    # Prior first six forecast hours against current last six observed hours.
    result = {s: residuals(previous[288:360], current[216:288], s) for s in systems}
    required = "G" if systems == SYSTEMS else systems
    if any(not result[k]["position_m"]["n"] for k in required):
        raise ValueError("no overlapping reference data")
    return result


def compute(now, fetch=download):
    # UTC is used only for file discovery. Product epochs below stay in GPS time.
    cycle = now.replace(hour=now.hour//6*6, minute=0, second=0, microsecond=0)
    for lag in range(3):
        start = cycle - DAY - lag*SLOT
        try:
            raw = fetch(start)
        except urllib.error.HTTPError as exc:
            exc.close()
            if exc.code == 404:
                continue
            raise
        prior = fetch(start-SLOT)
        grid = parse(raw, start)
        series = states(grid)
        return {
            "schema": "o65m.orbits.lab.v1", "experimental": True, "watch_compatible": False,
            "start_gps_s": int((start+DAY-EPOCH).total_seconds()), "step_s": 900,
            "columns": ["x_m", "y_m", "z_m", "vx_m_s", "vy_m_s", "vz_m_s", "clock_us"],
            "sources": [{"url": source(t), "sha256": hashlib.sha256(b).hexdigest()}
                        for t, b in [(start, raw), (start-SLOT, prior)]],
            "coverage": {s: sum(k.startswith(s) for k in series) for s in SYSTEMS},
            "previous_6h": compare(parse(prior, start-SLOT), grid), "states": series,
        }
    raise RuntimeError("no recent ultra-rapid product, retaining prior object")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("output")
    args = parser.parse_args()
    result = compute(datetime.now(timezone.utc).replace(tzinfo=None))
    print(json.dumps({k: v for k, v in result.items() if k != "states"}, indent=2))
    with open(args.output, "w") as f:
        json.dump(result, f, separators=(",", ":"), allow_nan=False)
