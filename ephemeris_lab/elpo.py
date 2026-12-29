"""Offline o65m ELPO container inspector. Never fabricates native orbit or clock payloads."""
import argparse
from dataclasses import dataclass
from functools import reduce
import hashlib
import json
import math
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



PAYLOAD_MASK_BASE = 0x070E31C6
MU_GPS = 3.986005e14
MU_GAL = 3.986004418e14
MU_BDS = 3.986004418e14
OMEGA_E_GPS = 7.2921151467e-5
OMEGA_E_BDS = 7.2921150e-5


def _s32(v):
    return v - 0x100000000 if v >= 0x80000000 else v


def _s16(v):
    return v - 0x10000 if v >= 0x8000 else v


def _sN(v, bits):
    v &= (1 << bits) - 1
    return v - (1 << bits) if v >= (1 << (bits - 1)) else v


def unmask_words(words):
    """Remove per-satellite XOR obfuscation on ELPO payload words W[2..13]."""
    if len(words) < 17:
        raise ValueError("expected at least 17 content words")
    svid = words[0] >> 24
    mask = PAYLOAD_MASK_BASE ^ (svid << 12)
    out = list(words[:17])
    for idx in range(2, 14):
        out[idx] ^= mask
    return tuple(out)


def decode_kepler(kind, words):
    """Decode unmasked ELPO Keplerian orbital and clock parameters (read-only)."""
    u = unmask_words(words)
    svid = u[0] >> 24
    gh = u[0] & 0xFFFFFF
    sqrt_a = u[11] * (2.0 ** -19)
    healthy = sqrt_a > 1000.0
    if kind == "bds":
        return {
            "svid": svid,
            "gps_hour": gh,
            "healthy": healthy,
            "toe_s": (u[16] >> 16) * 32,
            "dn": _s16((u[1] >> 4) & 0xFFFF) * (2.0 ** -43) * math.pi,
            "cuc": _sN(((u[1] & 0xF) << 14) | (u[2] >> 18), 18) * (2.0 ** -31),
            "cus": _sN(u[2] & 0x3FFFF, 18) * (2.0 ** -31),
            "af0": _sN(u[3] >> 8, 24) * (2.0 ** -33),
            "af1": _sN(((u[3] & 0xFF) << 14) | (u[4] >> 18), 22) * (2.0 ** -50),
            "crs": _sN(u[4] & 0x3FFFF, 18) * (2.0 ** -6),
            "cic": _sN((u[5] >> 4) & 0x3FFFF, 18) * (2.0 ** -31),
            "cis": _sN(((u[5] & 0xF) << 14) | (u[6] >> 18), 18) * (2.0 ** -31),
            "crc": _sN(u[6] & 0x3FFFF, 18) * (2.0 ** -6),
            "idot": _sN(u[7], 14) * (2.0 ** -43) * math.pi,
            "omdot": _s16(u[8] & 0xFFFF) * (2.0 ** -43) * math.pi,
            "m0": _s32(u[9]) * (2.0 ** -31) * math.pi,
            "e": u[10] * (2.0 ** -33),
            "sqrt_a": sqrt_a,
            "om0": _s32(u[12]) * (2.0 ** -31) * math.pi,
            "i0": _s32(u[13]) * (2.0 ** -31) * math.pi,
            "w": _s32(u[14]) * (2.0 ** -31) * math.pi,
        }
    return {
        "svid": svid,
        "gps_hour": gh,
        "healthy": healthy,
        "idot": _sN(u[1], 14) * (2.0 ** -43) * math.pi,
        "toe_s": (u[2] >> 16) * 16,
        "af1": _s16(u[2] & 0xFFFF) * (2.0 ** -43),
        "crs": _s16(u[3] >> 16) * (2.0 ** -5),
        "dn": _s16(u[3] & 0xFFFF) * (2.0 ** -43) * math.pi,
        "cuc": _s16(u[4] >> 16) * (2.0 ** -29),
        "cus": _s16(u[4] & 0xFFFF) * (2.0 ** -29),
        "toc_s": (u[5] >> 16) * 16,
        "cic": _s16(u[5] & 0xFFFF) * (2.0 ** -29),
        "cis": _s16(u[6] >> 16) * (2.0 ** -29),
        "crc": _s16(u[6] & 0xFFFF) * (2.0 ** -5),
        "af0": _sN(u[7], 22) * (2.0 ** -31),
        "omdot": _s16(u[8] & 0xFFFF) * (2.0 ** -43) * math.pi,
        "m0": _s32(u[9]) * (2.0 ** -31) * math.pi,
        "e": u[10] * (2.0 ** -33),
        "sqrt_a": sqrt_a,
        "om0": _s32(u[12]) * (2.0 ** -31) * math.pi,
        "i0": _s32(u[13]) * (2.0 ** -31) * math.pi,
        "w": _s32(u[14]) * (2.0 ** -31) * math.pi,
    }


def eval_kepler_ecef(ep, tk_s, kind="gps"):
    """Evaluate decoded Keplerian ephemeris to ECEF (x, y, z) in meters."""
    mu = MU_GAL if kind == "gal" else (MU_BDS if kind == "bds" else MU_GPS)
    om_e = OMEGA_E_BDS if kind == "bds" else OMEGA_E_GPS
    a = ep["sqrt_a"] ** 2
    n = math.sqrt(mu / (a ** 3)) + ep.get("dn", 0.0)
    m = ep["m0"] + n * tk_s
    ecc = m
    for _ in range(10):
        ecc = m + ep["e"] * math.sin(ecc)
    sin_e, cos_e = math.sin(ecc), math.cos(ecc)
    nu = math.atan2(math.sqrt(1.0 - ep["e"] ** 2) * sin_e, cos_e - ep["e"])
    phi = nu + ep["w"]
    sin2, cos2 = math.sin(2.0 * phi), math.cos(2.0 * phi)
    u = phi + ep.get("cus", 0.0) * sin2 + ep.get("cuc", 0.0) * cos2
    r = a * (1.0 - ep["e"] * cos_e) + ep.get("crs", 0.0) * sin2 + ep.get("crc", 0.0) * cos2
    inc = ep["i0"] + ep.get("cis", 0.0) * sin2 + ep.get("cic", 0.0) * cos2 + ep["idot"] * tk_s
    xp, yp = r * math.cos(u), r * math.sin(u)
    om = ep["om0"] + (ep["omdot"] - om_e) * tk_s - om_e * ep["toe_s"]
    return (
        xp * math.cos(om) - yp * math.cos(inc) * math.sin(om),
        xp * math.sin(om) + yp * math.cos(inc) * math.cos(om),
        yp * math.sin(inc),
    )


def audit_continuity(product):
    """Verify 6-hour segment-boundary continuity (tk=+21600s vs next segment tk=0s)."""
    by_sv = {}
    for row in product.rows:
        ep = decode_kepler(product.kind, row)
        by_sv.setdefault(ep["svid"], []).append(ep)
    healthy_svs, unhealthy_svs, errs = [], [], []
    for svid, seq in sorted(by_sv.items()):
        if not all(ep["healthy"] for ep in seq):
            unhealthy_svs.append(svid)
            continue
        healthy_svs.append(svid)
        if product.kind in ("gps", "gal", "bds"):
            for idx in range(len(seq) - 1):
                p0 = eval_kepler_ecef(seq[idx], 21600.0, product.kind)
                p1 = eval_kepler_ecef(seq[idx + 1], 0.0, product.kind)
                errs.append(math.dist(p0, p1))
    errs.sort()
    summary = {
        "healthy_svs": len(healthy_svs),
        "unhealthy_svs": unhealthy_svs,
        "boundaries": len(errs),
    }
    if errs:
        summary["p50_m"] = round(errs[len(errs) // 2], 3)
        summary["p95_m"] = round(errs[int(len(errs) * 0.95)], 3)
        summary["max_m"] = round(errs[-1], 3)
    return summary


def _svid_to_rinex(kind, svid):
    if kind == "gps":
        return f"G{svid:02d}" if svid <= 32 else f"R{svid - 64:02d}"
    if kind == "bds":
        return f"C{svid - 200:02d}"
    return f"E{svid - 100:02d}"


def audit_against_fit(product, fit_data, step_s=1800):
    """Compare decoded ELPO ECEF positions against an offline ephemeris_lab/fit.py model."""
    from . import fit as fit_mod
    if fit_data.get("schema") != "o65m.fit.lab.v1" or fit_data.get("interval_s") != 21600:
        raise ValueError("expected o65m.fit.lab.v1 six-hour fit artifact")
    fit_start_h = fit_data["start_gps_s"] // 3600
    fits = fit_data.get("fits", {})
    by_sv = {}
    for row in product.rows:
        ep = decode_kepler(product.kind, row)
        by_sv.setdefault(ep["svid"], []).append(ep)
    errs, matched = [], set()
    for svid, seq in sorted(by_sv.items()):
        key = _svid_to_rinex(product.kind, svid)
        blocks = fits.get(key)
        if not blocks or not all(ep["healthy"] for ep in seq):
            continue
        for ep in seq:
            blk_idx = (ep["gps_hour"] - fit_start_h) // 6
            if not (0 <= blk_idx < len(blocks)) or (ep["gps_hour"] - fit_start_h) % 6 != 0:
                continue
            blk = blocks[blk_idx]
            for tk in range(0, min(21600, blk["last_sample_s"]) + 1, step_s):
                p_elpo = eval_kepler_ecef(ep, float(tk), product.kind)
                p_fit = fit_mod.evaluate(blk, tk)[:3]
                errs.append(math.dist(p_elpo, p_fit))
                matched.add(key)
    errs.sort()
    out = {"matched_svs": len(matched), "samples": len(errs)}
    if errs:
        out["p50_m"] = round(errs[len(errs) // 2], 3)
        out["p95_m"] = round(errs[int(len(errs) * 0.95)], 3)
        out["max_m"] = round(errs[-1], 3)
    return out


EXPORTS = {"gps":"elpo_gps_gr.arh", "bds":"elpo_bds.arh", "gal":"elpo_gal.arh"}


def read_sample(path, kind):
    if path.is_symlink() or not path.is_file():
        raise ValueError(f"missing or invalid sample: {path.name}")
    with path.open("rb") as sample:
        return inspect(sample.read(SIZE*12*56+1), kind)


def report(kind, path, reference=None, orbits=None, continuity=False, fit_data=None):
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
        if continuity:
            record["continuity"] = audit_continuity(obj)
        if fit_data is not None:
            record["fit_comparison"] = audit_against_fit(obj, fit_data)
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
    parser.add_argument("--continuity", action="store_true")
    parser.add_argument("--fit", type=Path)
    args = parser.parse_args()
    try:
        orbits = json.loads(args.orbits.read_bytes()) if args.orbits else None
        fit_data = json.loads(args.fit.read_bytes()) if args.fit else None
        print(json.dumps(report(args.kind,args.sample,args.compare,orbits,continuity=args.continuity,fit_data=fit_data)))
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
