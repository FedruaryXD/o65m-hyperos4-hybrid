"""Offline o65m ELPO container inspector, decoder, and encoder."""
import argparse
from dataclasses import dataclass
from datetime import datetime, timezone
from functools import reduce
import gzip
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

# Official GLONASS-M antipodal FDMA channel assignment (slot 1..24 -> k in -7..+6).
GLONASS_FDMA_K = {
    1: 1, 2: -4, 3: 5, 4: 6, 5: 1, 6: -4, 7: 5, 8: 6,
    9: -2, 10: -7, 11: 0, 12: -1, 13: -2, 14: -7, 15: 0, 16: -1,
    17: 4, 18: -3, 19: 3, 20: 2, 21: 4, 22: -3, 23: 3, 24: 2,
}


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


def build_header(kind, svids):
    """Build a 17-word constellation header for Galileo or BeiDou containers."""
    if kind == "gps":
        return ()
    if kind not in HEADER:
        raise ValueError(f"unsupported constellation header kind: {kind}")
    mask = 0
    off = OFFSET[kind]
    lim = LIMIT[kind]
    for svid in svids:
        bit = svid - off
        if not (0 <= bit < lim):
            raise ValueError(f"svid {svid} out of range for {kind}")
        mask |= 1 << bit
    if mask == 0:
        raise ValueError("empty satellite bitmap")
    words = [0] * 17
    words[0] = HEADER[kind]
    words[1] = mask & 0xFFFFFFFF
    words[4] = (mask >> 32) & 0xFFFFFFFF
    if kind == "gal":
        words[15] = 0xFFFF0800
    return tuple(words)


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


def _clamp_signed(val, bits):
    lo = -(1 << (bits - 1))
    hi = (1 << (bits - 1)) - 1
    q = int(round(val))
    if q < lo:
        q = lo
    elif q > hi:
        q = hi
    return q & ((1 << bits) - 1)


def _clamp_unsigned(val, bits):
    hi = (1 << bits) - 1
    q = int(round(val))
    if q < 0:
        q = 0
    elif q > hi:
        q = hi
    return q & hi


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


def mask_words(words):
    """Apply per-satellite XOR obfuscation on ELPO payload words W[2..13] (involution)."""
    return unmask_words(words)


def decode_kepler(kind, words):
    """Decode a wire record, including observed flags and opaque auxiliary bits."""
    u = unmask_words(words)
    svid = u[0] >> 24
    gh = u[0] & 0xFFFFFF
    sqrt_a = u[11] * (2.0 ** -19)
    invalid = (u[5] & (1 << 22)) if kind == "bds" else (u[15] & (1 << 30))
    healthy = sqrt_a > 1000.0 and not invalid
    metadata = {
        "seg_idx": u[8] >> 24,
        "aux": u[15 if kind == "bds" else 16] >> 16,
    }
    if kind == "gps" and svid >= 65:
        nibble = (u[16] >> 12) & 0xF
        metadata["glonass_channel"] = nibble - 8 if nibble else None
    elif kind == "gps":
        metadata["gps_flag29"] = bool(u[15] & (1 << 29))
    if kind == "bds":
        return {
            **metadata,
            "bds_flag10": bool(u[15] & (1 << 10)),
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
    if kind == "gal":
        af0 = _sN(u[7], 31) * (2.0 ** -34)
        af1 = _sN((u[15] >> 8) & 0x1FFFFF, 21) * (2.0 ** -46)
    else:
        af0 = _sN(u[7], 22) * (2.0 ** -31)
        af1 = _s16(u[2] & 0xFFFF) * (2.0 ** -43)
    return {
        **metadata,
        "svid": svid,
        "gps_hour": gh,
        "healthy": healthy,
        "idot": _sN(u[1], 14) * (2.0 ** -43) * math.pi,
        "toe_s": (u[2] >> 16) * 16,
        "af1": af1,
        "crs": _s16(u[3] >> 16) * (2.0 ** -5),
        "dn": _s16(u[3] & 0xFFFF) * (2.0 ** -43) * math.pi,
        "cuc": _s16(u[4] >> 16) * (2.0 ** -29),
        "cus": _s16(u[4] & 0xFFFF) * (2.0 ** -29),
        "toc_s": (u[5] >> 16) * 16,
        "cic": _s16(u[5] & 0xFFFF) * (2.0 ** -29),
        "cis": _s16(u[6] >> 16) * (2.0 ** -29),
        "crc": _s16(u[6] & 0xFFFF) * (2.0 ** -5),
        "af0": af0,
        "omdot": _s16(u[8] & 0xFFFF) * (2.0 ** -43) * math.pi,
        "m0": _s32(u[9]) * (2.0 ** -31) * math.pi,
        "e": u[10] * (2.0 ** -33),
        "sqrt_a": sqrt_a,
        "om0": _s32(u[12]) * (2.0 ** -31) * math.pi,
        "i0": _s32(u[13]) * (2.0 ** -31) * math.pi,
        "w": _s32(u[14]) * (2.0 ** -31) * math.pi,
    }


def encode_kepler(kind, ep, *, seg_idx=None, w15=None, w16=None, glonass_channel=None):
    """Encode Keplerian orbital & clock parameters into a masked 17-word ELPO record."""
    svid = int(ep["svid"])
    gh = int(ep["gps_hour"])
    healthy = bool(ep.get("healthy", True))
    if seg_idx is None:
        seg_idx = ep.get("seg_idx", 0)
    # Stock carries a variable high halfword outside the orbit/clock fields.
    # Preserve it on edits. For fresh empty slots it changes after day one.
    aux = ep.get("aux", 2 if healthy else (0xFFFF if seg_idx < 4 else 0))
    if kind == "bds" and w15 is None:
        w15 = (aux << 16) | (0x5C1C if ep.get("bds_flag10", True) else 0x581C)
    if kind != "bds" and w16 is None:
        w16 = (aux << 16) | 0x15
        if healthy and kind == "gps" and svid >= 65:
            if glonass_channel is None:
                glonass_channel = ep.get("glonass_channel", GLONASS_FDMA_K.get(svid - 64))
            if glonass_channel is not None:
                if not -7 <= glonass_channel <= 6:
                    raise ValueError("GLONASS channel outside -7..6")
                w16 |= (glonass_channel + 8) << 12
    if kind == "gps" and w15 is None:
        w15 = 0x1C if healthy else 0x4000001C
        if svid <= 32 and ep.get("gps_flag29", not healthy):
            w15 |= 1 << 29
    w = [0] * 17
    w[0] = ((svid & 0xFF) << 24) | (gh & 0xFFFFFF)

    if not healthy:
        # Empty records keep the file-relative index but clear W8[23:16].
        w[8] = (seg_idx & 0xFF) << 24
        if kind == "bds":
            w[1] = 0x0A000000
            w[5] = 1 << 22
            w[15] = w15
            w[16] = 0 if w16 is None else w16
        else:
            w[1] = 0x00280000
            w[15] = 0x4000001C if w15 is None else w15
            w[16] = w16
        return mask_words(w)

    toe_s = int(ep.get("toe_s", (gh * 3600) % 604800))
    toc_s = int(ep.get("toc_s", toe_s))
    idot_q = _clamp_signed(ep.get("idot", 0.0) / (math.pi * (2.0 ** -43)), 14)
    dn_q = _clamp_signed(ep.get("dn", 0.0) / (math.pi * (2.0 ** -43)), 16)
    omdot_q = _clamp_signed(ep.get("omdot", 0.0) / (math.pi * (2.0 ** -43)), 16)
    m0_q = _clamp_signed(ep["m0"] / (math.pi * (2.0 ** -31)), 32)
    e_q = _clamp_unsigned(ep["e"] / (2.0 ** -33), 32)
    sqrt_a_q = _clamp_unsigned(ep["sqrt_a"] / (2.0 ** -19), 32)
    om0_q = _clamp_signed(ep["om0"] / (math.pi * (2.0 ** -31)), 32)
    i0_q = _clamp_signed(ep["i0"] / (math.pi * (2.0 ** -31)), 32)
    w_q = _clamp_signed(ep["w"] / (math.pi * (2.0 ** -31)), 32)

    w[8] = ((seg_idx & 0xFF) << 24) | (0xFF << 16) | omdot_q
    w[9] = m0_q
    w[10] = e_q
    w[11] = sqrt_a_q
    w[12] = om0_q
    w[13] = i0_q
    w[14] = w_q

    if kind == "bds":
        cuc_q = _clamp_signed(ep.get("cuc", 0.0) / (2.0 ** -31), 18)
        cus_q = _clamp_signed(ep.get("cus", 0.0) / (2.0 ** -31), 18)
        af0_q = _clamp_signed(ep.get("af0", 0.0) / (2.0 ** -33), 24)
        af1_q = _clamp_signed(ep.get("af1", 0.0) / (2.0 ** -50), 22)
        crs_q = _clamp_signed(ep.get("crs", 0.0) / (2.0 ** -6), 18)
        cic_q = _clamp_signed(ep.get("cic", 0.0) / (2.0 ** -31), 18)
        cis_q = _clamp_signed(ep.get("cis", 0.0) / (2.0 ** -31), 18)
        crc_q = _clamp_signed(ep.get("crc", 0.0) / (2.0 ** -6), 18)
        toe32 = _clamp_unsigned(toe_s // 32, 15)
        w[1] = 0x0A000000 | (dn_q << 4) | ((cuc_q >> 14) & 0xF)
        w[2] = ((cuc_q & 0x3FFF) << 18) | cus_q
        w[3] = (af0_q << 8) | ((af1_q >> 14) & 0xFF)
        w[4] = ((af1_q & 0x3FFF) << 18) | crs_q
        w[5] = (cic_q << 4) | ((cis_q >> 14) & 0xF)
        w[6] = ((cis_q & 0x3FFF) << 18) | crc_q
        w[7] = (1 << 31) | (toe32 << 16) | idot_q
        w[15] = w15
        w[16] = (toe32 << 16) if w16 is None else w16
    else:
        crs_q = _clamp_signed(ep.get("crs", 0.0) / (2.0 ** -5), 16)
        cuc_q = _clamp_signed(ep.get("cuc", 0.0) / (2.0 ** -29), 16)
        cus_q = _clamp_signed(ep.get("cus", 0.0) / (2.0 ** -29), 16)
        cic_q = _clamp_signed(ep.get("cic", 0.0) / (2.0 ** -29), 16)
        cis_q = _clamp_signed(ep.get("cis", 0.0) / (2.0 ** -29), 16)
        crc_q = _clamp_signed(ep.get("crc", 0.0) / (2.0 ** -5), 16)
        toe16 = _clamp_unsigned(toe_s // 16, 16)
        toc16 = _clamp_unsigned(toc_s // 16, 16)
        w[1] = 0x00280000 | idot_q
        w[3] = (crs_q << 16) | dn_q
        w[4] = (cuc_q << 16) | cus_q
        w[5] = (toc16 << 16) | cic_q
        w[6] = (cis_q << 16) | crc_q
        if kind == "gal":
            af0_q = _clamp_signed(ep.get("af0", 0.0) / (2.0 ** -34), 31)
            af1_q = _clamp_signed(ep.get("af1", 0.0) / (2.0 ** -46), 21)
            w[2] = toe16 << 16
            w[7] = (1 << 31) | af0_q
            w[15] = ((af1_q << 8) | 0x1C) if w15 is None else w15
        else:
            af0_q = _clamp_signed(ep.get("af0", 0.0) / (2.0 ** -31), 22)
            af1_q = _clamp_signed(ep.get("af1", 0.0) / (2.0 ** -43), 16)
            w[2] = (toe16 << 16) | af1_q
            w[7] = (1 << 31) | af0_q
            w[15] = w15
        w[16] = w16

    return mask_words(w)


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


def parse_sp3(path):
    """Parse an SP3-c/d file (.sp3 or .sp3.gz) into dict['G01' -> [(gps_s, x, y, z, clk_s)]]."""
    gps0 = datetime(1980, 1, 6, 0, 0, 0, tzinfo=timezone.utc)
    path = Path(path)
    opener = gzip.open if path.suffix == ".gz" else open
    out = {}
    cur_t = None
    with opener(path, "rt", encoding="ascii", errors="replace") as fh:
        for line in fh:
            if line.startswith("* "):
                parts = line[2:].split()
                yr, mo, dy, hr, mn = map(int, parts[:5])
                sc = float(parts[5])
                dt = datetime(yr, mo, dy, hr, mn, int(sc), tzinfo=timezone.utc)
                cur_t = (dt - gps0).total_seconds() + (sc - int(sc))
            elif line.startswith("P") and cur_t is not None and len(line) >= 60:
                key = f"{line[1]}{int(line[2:4]):02d}"
                x = float(line[4:18]) * 1000.0
                y = float(line[18:32]) * 1000.0
                z = float(line[32:46]) * 1000.0
                clk_us = float(line[46:60])
                clk_s = None if clk_us >= 999999.0 else clk_us * 1e-6
                out.setdefault(key, []).append((cur_t, x, y, z, clk_s))
    return out


def audit_against_sp3(product, sp3_data):
    """Audit decoded ELPO 3D ECEF orbit (m) and clock (ns) against parsed SP3 samples."""
    by_sv = {}
    for row in product.rows:
        ep = decode_kepler(product.kind, row)
        if ep["healthy"]:
            by_sv.setdefault(ep["svid"], []).append(ep)
    pos_errs, clk_errs_ns, matched = [], [], set()
    for svid, seq in sorted(by_sv.items()):
        key = _svid_to_rinex(product.kind, svid)
        samples = sp3_data.get(key)
        if not samples:
            continue
        for ep in seq:
            seg_t0 = ep["gps_hour"] * 3600.0
            seg_t1 = seg_t0 + 21600.0
            for t, sx, sy, sz, sclk in samples:
                if seg_t0 <= t < seg_t1:
                    dt_toe = (t % 604800.0) - ep["toe_s"]
                    if dt_toe > 302400.0:
                        dt_toe -= 604800.0
                    elif dt_toe < -302400.0:
                        dt_toe += 604800.0
                    p_elpo = eval_kepler_ecef(ep, dt_toe, product.kind)
                    pos_errs.append(math.dist(p_elpo, (sx, sy, sz)))
                    matched.add(key)
                    if sclk is not None:
                        c_elpo = ep["af0"] + ep["af1"] * dt_toe
                        clk_errs_ns.append(abs(c_elpo - sclk) * 1e9)
    pos_errs.sort()
    clk_errs_ns.sort()
    out = {"matched_svs": len(matched), "pos_samples": len(pos_errs), "clk_samples": len(clk_errs_ns)}
    if pos_errs:
        out["pos_p50_m"] = round(pos_errs[len(pos_errs) // 2], 3)
        out["pos_p95_m"] = round(pos_errs[int(len(pos_errs) * 0.95)], 3)
        out["pos_max_m"] = round(pos_errs[-1], 3)
    if clk_errs_ns:
        out["clk_p50_ns"] = round(clk_errs_ns[len(clk_errs_ns) // 2], 2)
        out["clk_p95_ns"] = round(clk_errs_ns[int(len(clk_errs_ns) * 0.95)], 2)
        out["clk_max_ns"] = round(clk_errs_ns[-1], 2)
    return out


EXPORTS = {"gps":"elpo_gps_gr.arh", "bds":"elpo_bds.arh", "gal":"elpo_gal.arh"}


def read_sample(path, kind):
    if path.is_symlink() or not path.is_file():
        raise ValueError(f"missing or invalid sample: {path.name}")
    with path.open("rb") as sample:
        return inspect(sample.read(SIZE*12*56+1), kind)


def report(kind, path, reference=None, orbits=None, continuity=False, fit_data=None, sp3_data=None):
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
        if sp3_data is not None:
            record["sp3_audit"] = audit_against_sp3(obj, sp3_data)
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
    parser.add_argument("--sp3", type=Path)
    args = parser.parse_args()
    try:
        orbits = json.loads(args.orbits.read_bytes()) if args.orbits else None
        fit_data = json.loads(args.fit.read_bytes()) if args.fit else None
        sp3_data = parse_sp3(args.sp3) if args.sp3 else None
        print(json.dumps(report(args.kind,args.sample,args.compare,orbits,
                                continuity=args.continuity,fit_data=fit_data,sp3_data=sp3_data)))
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
