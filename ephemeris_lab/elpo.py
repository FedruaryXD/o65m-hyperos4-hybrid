"""Offline o65m ELPO container inspector. Never fabricates native orbit or clock payloads."""
import argparse
from dataclasses import dataclass
from functools import reduce
import hashlib
import json
import operator
from pathlib import Path
import struct

SIZE = 72
HEADER = {"bds": 0xff000003, "gal": 0xfe000000}
OFFSET = {"bds": 201, "gal": 101}
LIMIT = {"bds": 54, "gal": 36}
GR = tuple(range(1,33)) + tuple(range(65,89))


def pack(words):
    if len(words) != 17:
        raise ValueError("expected 17 content words")
    return struct.pack("<18I", *words, reduce(operator.xor, words))


def unpack(raw):
    words = struct.unpack("<18I", raw)
    if reduce(operator.xor, words):
        raise ValueError("record checksum mismatch")
    return words[:-1]


def slots(kind, head):
    if kind == "gps":
        return GR
    if kind not in HEADER or head[0] != HEADER[kind]:
        raise ValueError("unknown constellation header")
    mask = head[1] | head[4] << 32
    if mask == 0 or mask >> LIMIT[kind]:
        raise ValueError("unsupported satellite bitmap")
    return tuple(OFFSET[kind]+i for i in range(LIMIT[kind]) if mask & (1<<i))


@dataclass(frozen=True)
class Container:
    kind: str
    header: tuple
    first_hour: int
    # Immutable serialized data rows, including original epoch & satellite ID.
    rows: tuple

    def encode(self):
        ids = slots(self.kind, self.header)
        if len(self.rows) != len(ids)*12:
            raise ValueError("expected twelve complete segments")
        buf = bytearray(pack(self.header) if self.kind != "gps" else b"")
        for i, row in enumerate(self.rows):
            expected = (ids[i%len(ids)] << 24) | (self.first_hour + 6*(i//len(ids)))
            if expected != row[0]:
                raise ValueError("incorrect segment, satellite or record ordering")
            buf.extend(pack(row))
        return bytes(buf)

    def summary(self):
        raw = self.encode()
        ids = slots(self.kind, self.header)
        # Only a byte-level diagnostic, never a statement about positioning accuracy.
        repeated = [sv for i, sv in enumerate(ids)
                    if len({r[9:15] for r in self.rows[i::len(ids)]}) == 1]
        return {"kind":self.kind, "sha256":hashlib.sha256(raw).hexdigest(),
                "first_hour":self.first_hour, "end_exclusive":self.first_hour+72,
                "header":list(self.header), "svid":ids,
                "unchanged_words_9_14":repeated, "size":len(raw),
                "payload_verified":False}


def inspect(raw, kind):
    if not raw or len(raw)%SIZE or len(raw)>SIZE*12*56:
        raise ValueError("invalid ELPO size")
    header = () if kind == "gps" else unpack(raw[:SIZE])
    ids = slots(kind, header)
    off = SIZE if header else 0
    if len(raw) != off+12*len(ids)*SIZE:
        raise ValueError("length and slot count disagree")
    rows = tuple(unpack(raw[i:i+SIZE]) for i in range(off, len(raw), SIZE))
    gh = rows[0][0] & 0xffffff
    if not 350000 <= gh <= 600000 or gh%6:
        raise ValueError("unexpected start epoch")
    result = Container(kind, header, gh, rows)
    if result.encode() != raw:
        raise ValueError("non-lossless container")
    return result


def compare(a, b):
    if a.kind != b.kind or a.first_hour != b.first_hour:
        raise ValueError("compare only identical constellations and start epochs")
    x, y = ({row[0]:row for row in obj.rows} for obj in (a,b))
    common = x.keys() & y.keys()
    return {"common":len(common), "left_only":len(x)-len(common), "right_only":len(y)-len(common),
            "word_mismatches":[sum(x[k][j]!=y[k][j] for k in common) for j in range(17)]}


def audit_coverage(product, orbits):
    """Match only at exact epoch. Never fill missing native slots from another satellite."""
    if (orbits.get("schema") != "o65m.orbits.lab.v2" or orbits.get("step_s") != 900
            or orbits["start_gps_s"] % 21600):
        raise ValueError("need four-system batch on a six-hour boundary")
    offset_h = product.first_hour - orbits["start_gps_s"]//3600
    first = max(0, offset_h)
    last = min(24, offset_h + 72)
    if first >= last:
        raise ValueError("no common GPS hours")
    def identity(svid):
        if product.kind == "gps":
            return f"G{svid:02d}" if svid <= 32 else f"R{svid-64:02d}"
        if product.kind == "bds":
            return f"C{svid-200:02d}"
        return f"E{svid-100:02d}"

    wanted = {identity(s) for s in slots(product.kind,product.header)}
    provided = {key for key, values in orbits["states"].items() if len(values) == 96}
    return {"match":len(wanted & provided), "missing":sorted(wanted-provided),
            "missing_clock":sorted(key for key in wanted & provided
                                   if any(row[6] is None for row in orbits["states"][key][first*4:last*4])),
            "overlap_hours":last-first, "uncovered_hours":72-(last-first)}


EXPORTS = {"gps":"elpo_gps_gr.arh", "bds":"elpo_bds.arh", "gal":"elpo_gal.arh"}


def read_sample(path, kind):
    if path.is_symlink() or not path.is_file():
        raise ValueError(f"missing or invalid sample: {path.name}")
    with path.open("rb") as sample:
        return inspect(sample.read(SIZE*12*56+1), kind)


def report(kind, path, reference=None, orbits=None):
    if kind == "batch":
        products = {key:read_sample(path/name,key) for key,name in EXPORTS.items()}
        if len({obj.first_hour for obj in products.values()}) != 1:
            raise ValueError("mixed ELPO start epochs")
    else:
        products = {kind:read_sample(path,kind)}
    summaries = {}
    for key, obj in products.items():
        record = obj.summary()
        if reference:
            ref = reference/EXPORTS[key] if kind == "batch" else reference
            record["comparison"] = compare(obj,read_sample(ref,key))
        if orbits is not None:
            record["coverage"] = audit_coverage(obj,orbits)
        summaries[key] = record
    if kind != "batch":
        return summaries[kind]
    return dict(first_hour=products["gps"].first_hour, provenance_verified=False,
                payload_verified=False, samples=summaries)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("kind", choices=(*EXPORTS,"batch"))
    parser.add_argument("sample", type=Path)
    parser.add_argument("--compare", type=Path)
    parser.add_argument("--orbits", type=Path)
    args = parser.parse_args()
    try:
        orbits = json.loads(args.orbits.read_bytes()) if args.orbits else None
        print(json.dumps(report(args.kind,args.sample,args.compare,orbits)))
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
