"""Offline, independently fitted orbit/clock model. Never emits an Airoha file."""
import argparse
from datetime import datetime
from functools import lru_cache
import hashlib
import json
import math
from pathlib import Path

from . import compute as c

STEP = 300
PER_BLOCK = 21600 // STEP
DEGREE = 14


def basis(t, degree):
    vals = [1.0, t]
    for _ in range(2, degree + 1):
        vals.append(2 * t * vals[-1] - vals[-2])
    return vals[:degree+1]


def dot(a, b):
    return math.fsum(x*y for x, y in zip(a, b, strict=True))


@lru_cache(maxsize=12)
def design(indices, degree):
    # Thin QR by modified Gram-Schmidt. Cache the small, fixed time design.
    if len(indices) <= degree:
        raise ValueError("insufficient knots")
    matrix = [basis(2*i/PER_BLOCK-1, degree) for i in indices]
    q, r = [], []
    for column in zip(*matrix):
        v, projection = column, []
        for direction in q:
            length = dot(direction, v)
            projection.append(length)
            v = [x - length*y for x, y in zip(v, direction)]
        norm = math.sqrt(dot(v, v))
        if norm < 1e-12:
            raise ValueError("rank deficient orbit fit")
        q.append([x/norm for x in v])
        r.append(projection + [norm])
    return q, r


def coefficients(values, train, degree):
    q, r = design(train, degree)
    targets = [values[i] for i in train]
    result = [0.0] * (degree + 1)
    for i in reversed(range(degree+1)):
        rhs = dot(q[i], targets) - math.fsum(r[k][i]*result[k] for k in range(i+1, degree+1))
        result[i] = rhs / r[i][i]
    return result


def segment(samples):
    n = len(samples)
    if n not in (72,73) or not all(samples):
        raise ValueError("need contiguous samples")
    test = tuple(range(1, n-1, 2))
    train = tuple(i for i in range(n) if i not in test)
    columns = list(zip(*samples))
    # High radial excursion (e.g. eccentric Galileo) needs additional terms.
    # Select only from training knots to keep the check points independent.
    radii = [math.hypot(*samples[i][:3]) for i in train]
    degree = 22 if max(radii)-min(radii) > 1_000_000 else DEGREE
    model = [coefficients(v, train, degree) for v in columns[:3]]
    clock = None if None in columns[3] else coefficients(columns[3], train, 2)
    errs, times = [], []
    for i in test:
        row = basis(2*i/PER_BLOCK-1, degree)
        errs.append(math.dist([dot(v, row) for v in model], samples[i][:3]))
        if clock:
            times.append(abs(dot(clock, row[:3])-samples[i][3])*1000)
    return {"last_sample_s": (n-1)*STEP, "xyz_m": model, "clock_us": clock,
            "holdout_m": max(errs), "holdout_ns": max(times, default=None)}


def evaluate(block, seconds):
    if not 0 <= seconds <= block["last_sample_s"]:
        raise ValueError("extrapolation is disabled")
    t = basis(seconds/10800-1, len(block["xyz_m"][0])-1)
    xyz = [dot(v, t) for v in block["xyz_m"]]
    return xyz + [None if block["clock_us"] is None else dot(block["clock_us"], t[:3])]


def generate(files, start, product):
    if start.hour % 6 or start.minute or start.second or start.microsecond:
        raise ValueError("expected GPS six-hour boundary")
    if product == "gbm" and start.hour:
        raise ValueError("GBM needs GPS midnight")
    if len(files) != (3 if product == "gbm" else 1):
        raise ValueError("need three successive GBM days or one WHU/GFZ product")
    parts, sources = [], []
    for day, path in enumerate(files):
        data = path.read_bytes()
        grid = c.parse(data, start + day*c.DAY, product=product)
        sources.append(hashlib.sha256(data).hexdigest())
        if product != "gbm":
            grid = grid[288:]
        for pos in range(0, 288, PER_BLOCK):
            parts.append(grid[pos:pos+PER_BLOCK+1])
    satellites = sorted({sv for p in parts for sv in p[0] if sv[0] in c.SYSTEMS and
                         (product != "whu" or sv[0] == "C")})
    fitted, gaps = {}, []
    for sv in satellites:
        if any(not row.get(sv) for part in parts for row in part):
            gaps.append(sv)
            continue
        fitted[sv] = [segment([row[sv] for row in part]) for part in parts]
    if not fitted:
        raise ValueError("no complete series")
    first = start if product == "gbm" else start + c.DAY
    return {"schema":"o65m.fit.lab.v1", "watch_compatible":False, "experimental":True,
            "source":product, "sha256":sources, "mode":"replay" if product == "gbm" else "prediction",
            "start_gps_s":int((first-c.EPOCH).total_seconds()), "interval_s":21600,
            "segments":len(parts), "omitted":gaps, "fits":fitted}


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("product", choices=["gbm", "whu", "gfz"])
    parser.add_argument("start", type=datetime.fromisoformat, help="SP3 first epoch, GPS calendar")
    parser.add_argument("output", type=Path)
    parser.add_argument("files", type=Path, nargs="+")
    args = parser.parse_args()
    if args.output.suffix != ".json":
        parser.error("offline JSON only")
    result = generate(args.files, args.start, args.product)
    args.output.write_text(json.dumps(result, allow_nan=False, separators=(",",":")))
    blocks = [block for series in result["fits"].values() for block in series]
    print(result["mode"], "satellites",len(result["fits"]),"blocks",len(blocks),"omitted",result["omitted"])
    for metric in ["holdout_m","holdout_ns"]:
        print(metric,c.metrics([r[metric] for r in blocks if r[metric] is not None]))
