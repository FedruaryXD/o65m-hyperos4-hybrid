"""Offline SP3 -> 72-hour ELPO (.arh) encoder with equinoctial Keplerian fitter and RK4 propagator."""
import argparse
import json
import math
from pathlib import Path

from . import elpo

# Earth & third-body constants (WGS-84 / EGM96 / IAU) for 24h->72h RK4 propagation.
_MU_E = 3.986004418e14
_R_E = 6378137.0
_J2 = 1.08262668e-3
_J4 = -1.61962159e-6
_C22 = 1.57446037e-6
_S22 = -9.03803807e-7
_MU_SUN = 1.32712440018e20
_MU_MOON = 4.902800066e12
_AU = 149597870700.0

# Lab quality limit on the decoded six-hour fit, not a receiver specification.
_GAL_MAX_FIT_M = 25.0

_STEPS = (1e-3, 1e-7, 1e-7, 1e-7, 1e-7, 1e-7, 1e-11, 1e-11, 1e-11, 1e-8, 1e-8, 1e-2, 1e-2, 1e-8, 1e-8)
_DIFF9 = (1 / 280, -4 / 105, 1 / 5, -4 / 5, 0.0, 4 / 5, -1 / 5, 4 / 105, -1 / 280)


def _solve_linear(A, b):
    n = len(b)
    M = [row[:] + [b[i]] for i, row in enumerate(A)]
    for i in range(n):
        piv = max(range(i, n), key=lambda r: abs(M[r][i]))
        M[i], M[piv] = M[piv], M[i]
        d = M[i][i]
        if abs(d) < 1e-30:
            return None
        inv = 1.0 / d
        for j in range(i, n + 1):
            M[i][j] *= inv
        for r in range(n):
            if r != i and M[r][i] != 0.0:
                f = M[r][i]
                for j in range(i, n + 1):
                    M[r][j] -= f * M[i][j]
    return [M[i][n] for i in range(n)]


def _osculating_init_eq(samples, toe_s, kind):
    mu = elpo.MU_GAL if kind == "gal" else (elpo.MU_BDS if kind == "bds" else elpo.MU_GPS)
    om_e = elpo.OMEGA_E_BDS if kind == "bds" else elpo.OMEGA_E_GPS
    t0, x0, y0, z0 = samples[0][:4]
    t1, x1, y1, z1 = samples[1][:4]
    t2, x2, y2, z2 = samples[2][:4]
    dt = t1 - t0
    vx_e = (-3 * x0 + 4 * x1 - x2) / (2 * dt)
    vy_e = (-3 * y0 + 4 * y1 - y2) / (2 * dt)
    vz_e = (-3 * z0 + 4 * z1 - z2) / (2 * dt)
    rx, ry, rz = x0, y0, z0
    vx = vx_e - om_e * ry
    vy = vy_e + om_e * rx
    vz = vz_e
    r = math.sqrt(rx * rx + ry * ry + rz * rz)
    v2 = vx * vx + vy * vy + vz * vz
    hx, hy, hz = ry * vz - rz * vy, rz * vx - rx * vz, rx * vy - ry * vx
    h = math.sqrt(hx * hx + hy * hy + hz * hz)
    nx, ny = -hy, hx
    n_norm = math.hypot(nx, ny)
    rdotv = rx * vx + ry * vy + rz * vz
    ex_v = ((v2 - mu / r) * rx - rdotv * vx) / mu
    ey_v = ((v2 - mu / r) * ry - rdotv * vy) / mu
    ez_v = ((v2 - mu / r) * rz - rdotv * vz) / mu
    e = math.sqrt(ex_v * ex_v + ey_v * ey_v + ez_v * ez_v)
    a = 1.0 / (2.0 / r - v2 / mu)
    i0 = math.acos(max(-1.0, min(1.0, hz / h)))
    om0 = (math.atan2(ny, nx) + om_e * toe_s + math.pi) % (2 * math.pi) - math.pi
    if e > 1e-8 and n_norm > 1e-8:
        cos_w = max(-1.0, min(1.0, (nx * ex_v + ny * ey_v) / (n_norm * e)))
        w = math.acos(cos_w)
        if ez_v < 0:
            w = -w
        cos_nu = max(-1.0, min(1.0, (ex_v * rx + ey_v * ry + ez_v * rz) / (e * r)))
        nu = math.acos(cos_nu)
        if rdotv < 0:
            nu = -nu
    else:
        w = 0.0
        nu = math.atan2(rz / max(math.sin(i0), 1e-8), (nx * rx + ny * ry) / max(n_norm, 1e-8))
    ecc = 2.0 * math.atan2(math.sqrt(max(0.0, 1 - e)) * math.sin(nu / 2), math.sqrt(1 + e) * math.cos(nu / 2))
    m0 = ecc - e * math.sin(ecc)
    lam0 = (w + m0 + math.pi) % (2 * math.pi) - math.pi
    return [math.sqrt(a), e * math.cos(w), e * math.sin(w), i0, om0, lam0,
            0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0]


def _eq_to_ep(p, toe_s):
    ex, ey = p[1], p[2]
    e = math.hypot(ex, ey)
    w = math.atan2(ey, ex) if e > 1e-12 else 0.0
    m0 = (p[5] - w + math.pi) % (2 * math.pi) - math.pi
    om0 = (p[4] + math.pi) % (2 * math.pi) - math.pi
    return {
        "sqrt_a": p[0], "e": e, "i0": p[3], "om0": om0, "w": w, "m0": m0,
        "dn": p[6], "idot": p[7], "omdot": p[8],
        "cuc": p[9], "cus": p[10], "crc": p[11], "crs": p[12], "cic": p[13], "cis": p[14],
        "toe_s": toe_s, "toc_s": toe_s,
    }


def _lm_pass(p, active, pts, toe_s, kind, max_iter=18, lam=1e-4):
    m = len(active)

    def eval_vec(vec, tk):
        return elpo.eval_kepler_ecef(_eq_to_ep(vec, toe_s), tk, kind)

    def cost(vec):
        s = 0.0
        for tk, sx, sy, sz in pts:
            ex, ey, ez = eval_vec(vec, tk)
            s += (ex - sx) ** 2 + (ey - sy) ** 2 + (ez - sz) ** 2
        return s

    cur_cost = cost(p)
    for _ in range(max_iter):
        JTJ = [[0.0] * m for _ in range(m)]
        JTr = [0.0] * m
        for tk, sx, sy, sz in pts:
            ex, ey, ez = eval_vec(p, tk)
            rx, ry, rz = sx - ex, sy - ey, sz - ez
            J = [None] * m
            for idx_a, k in enumerate(active):
                h = _STEPS[k]
                p[k] += h
                px, py, pz = eval_vec(p, tk)
                p[k] -= h
                J[idx_a] = ((px - ex) / h, (py - ey) / h, (pz - ez) / h)
            for i in range(m):
                ji = J[i]
                JTr[i] += ji[0] * rx + ji[1] * ry + ji[2] * rz
                for j in range(i, m):
                    jj = J[j]
                    JTJ[i][j] += ji[0] * jj[0] + ji[1] * jj[1] + ji[2] * jj[2]
        diag = [math.sqrt(max(JTJ[i][i], 1e-30)) for i in range(m)]
        A = [[0.0] * m for _ in range(m)]
        b = [JTr[i] / diag[i] for i in range(m)]
        for i in range(m):
            for j in range(i, m):
                v = JTJ[i][j] / (diag[i] * diag[j])
                A[i][j] = v
                A[j][i] = v
            A[i][i] += lam
        dp_s = _solve_linear(A, b)
        if dp_s is None:
            lam *= 10.0
            continue
        cand = p[:]
        for idx_a, k in enumerate(active):
            cand[k] += dp_s[idx_a] / diag[idx_a]
        if math.hypot(cand[1], cand[2]) > 0.5 or cand[0] < 1000.0:
            lam *= 10.0
            continue
        new_cost = cost(cand)
        if new_cost < cur_cost:
            rel = (cur_cost - new_cost) / max(cur_cost, 1e-12)
            p = cand
            cur_cost = new_cost
            lam = max(1e-10, lam * 0.25)
            if rel < 1e-9:
                break
        else:
            lam *= 10.0
            if lam > 1e8:
                break
    return p, cur_cost


def fit_kepler_6h(samples, toe_s, kind="gps"):
    """Fit 15-parameter broadcast Keplerian ephemeris + linear clock (af0, af1) over a 6h window.

    samples: sequence of (tk_s, x_m, y_m, z_m) or (tk_s, x_m, y_m, z_m, clk_s).
    Returns (ep_dict, rms_m, max_m).
    """
    if len(samples) < 12:
        raise ValueError("need at least 12 samples for 6h Keplerian fit")
    pos_only = [(s[0], s[1], s[2], s[3]) for s in samples]
    pts = pos_only[::2] if len(pos_only) > 40 else pos_only
    p = _osculating_init_eq(pos_only, toe_s, kind)
    p, _ = _lm_pass(p, [0, 1, 2, 3, 4, 5], pts, toe_s, kind, max_iter=10, lam=1e-3)
    # Near-equatorial GEO orbits (e.g. BDS C01-C05, i0 < ~8.6 deg) have collinear
    # dn and omdot; fixing omdot=0 avoids opposite-sign drift hitting 16-bit clamps.
    full_active = [k for k in range(15) if not (abs(p[3]) < 0.15 and k == 8)]
    p, _ = _lm_pass(p, full_active, pts, toe_s, kind, max_iter=20, lam=1e-4)
    ep = _eq_to_ep(p, toe_s)

    # Linear least-squares clock fit: clk(tk) = af0 + af1 * tk
    clk_pts = [(s[0], s[4]) for s in samples if len(s) >= 5 and s[4] is not None]
    if len(clk_pts) >= 2:
        n = float(len(clk_pts))
        st = sum(t for t, _ in clk_pts)
        sc = sum(c for _, c in clk_pts)
        stt = sum(t * t for t, _ in clk_pts)
        stc = sum(t * c for t, c in clk_pts)
        denom = n * stt - st * st
        if abs(denom) > 1e-12:
            ep["af1"] = (n * stc - st * sc) / denom
            ep["af0"] = (sc - ep["af1"] * st) / n
        else:
            ep["af0"], ep["af1"] = sc / n, 0.0
    elif len(clk_pts) == 1:
        ep["af0"], ep["af1"] = clk_pts[0][1], 0.0
    else:
        ep["af0"], ep["af1"] = 0.0, 0.0

    errs = [math.dist(elpo.eval_kepler_ecef(ep, tk, kind), (sx, sy, sz)) for tk, sx, sy, sz in pos_only]
    rms = math.sqrt(sum(e * e for e in errs) / len(errs))
    return ep, rms, max(errs)


def _gmst_rad(gps_s):
    d_j2000 = (gps_s - 18.0 - 630763200.0) / 86400.0
    return math.radians((280.46061837 + 360.98564736629 * d_j2000) % 360.0)


def _sun_pos_eci(gps_s):
    d = (gps_s - 630763200.0) / 86400.0
    L = math.radians((280.460 + 0.9856474 * d) % 360.0)
    g = math.radians((357.528 + 0.9856003 * d) % 360.0)
    lam = L + math.radians(1.915) * math.sin(g) + math.radians(0.020) * math.sin(2 * g)
    eps = math.radians(23.439 - 0.0000004 * d)
    r = (1.00014 - 0.01671 * math.cos(g) - 0.00014 * math.cos(2 * g)) * _AU
    return (r * math.cos(lam), r * math.cos(eps) * math.sin(lam), r * math.sin(eps) * math.sin(lam))


def _moon_pos_eci(gps_s):
    T = (gps_s - 630763200.0) / (86400.0 * 36525.0)
    L0 = math.radians((218.316 + 481267.8813 * T) % 360.0)
    l = math.radians((134.963 + 477198.8676 * T) % 360.0)
    lp = math.radians((357.529 + 35999.0503 * T) % 360.0)
    F = math.radians((93.272 + 483202.0175 * T) % 360.0)
    D = math.radians((297.850 + 445267.1115 * T) % 360.0)
    lam = L0 + math.radians(
        6.289 * math.sin(l) - 1.274 * math.sin(l - 2 * D)
        + 0.658 * math.sin(2 * D) + 0.214 * math.sin(2 * l) - 0.186 * math.sin(lp)
    )
    beta = math.radians(5.128 * math.sin(F) + 0.281 * math.sin(l + F) + 0.278 * math.sin(F - l))
    r = (385001.0 - 20905.0 * math.cos(l) - 3699.0 * math.cos(2 * D - l) - 2956.0 * math.cos(2 * D)) * 1000.0
    eps = math.radians(23.4393 - 0.0130 * T)
    cb = math.cos(beta)
    xe, ye, ze = r * cb * math.cos(lam), r * cb * math.sin(lam), r * math.sin(beta)
    return (xe, ye * math.cos(eps) - ze * math.sin(eps), ye * math.sin(eps) + ze * math.cos(eps))


def _rot_z(x, y, z, ang):
    c, s = math.cos(ang), math.sin(ang)
    return (c * x - s * y, s * x + c * y, z)


def _accel_eci(t_gps, x, y, z):
    r2 = x * x + y * y + z * z
    r = math.sqrt(r2)
    r3 = r2 * r
    k0 = -_MU_E / r3
    ax, ay, az = k0 * x, k0 * y, k0 * z
    z2_r2 = (z * z) / r2
    re2_r2 = (_R_E * _R_E) / r2
    f2 = 1.5 * _J2 * _MU_E * re2_r2 / r3
    ax += f2 * x * (5.0 * z2_r2 - 1.0)
    ay += f2 * y * (5.0 * z2_r2 - 1.0)
    az += f2 * z * (5.0 * z2_r2 - 3.0)
    f4 = -0.625 * _J4 * _MU_E * (re2_r2 * re2_r2) / r3
    ax += f4 * x * (3.0 - 42.0 * z2_r2 + 63.0 * z2_r2 * z2_r2)
    ay += f4 * y * (3.0 - 42.0 * z2_r2 + 63.0 * z2_r2 * z2_r2)
    az += f4 * z * (15.0 - 70.0 * z2_r2 + 63.0 * z2_r2 * z2_r2)
    th = _gmst_rad(t_gps)
    xe, ye, ze = _rot_z(x, y, z, -th)
    r5 = r3 * r2
    r7 = r5 * r2
    q = _C22 * (xe * xe - ye * ye) + 2.0 * _S22 * xe * ye
    c0 = 3.0 * _MU_E * _R_E * _R_E
    axe = c0 * ((2.0 * _C22 * xe + 2.0 * _S22 * ye) / r5 - 5.0 * xe * q / r7)
    aye = c0 * ((-2.0 * _C22 * ye + 2.0 * _S22 * xe) / r5 - 5.0 * ye * q / r7)
    aze = c0 * (-5.0 * ze * q / r7)
    ax2, ay2, az2 = _rot_z(axe, aye, aze, th)
    ax += ax2
    ay += ay2
    az += az2
    for mu_b, pos_fn in ((_MU_SUN, _sun_pos_eci), (_MU_MOON, _moon_pos_eci)):
        bx, by, bz = pos_fn(t_gps)
        dx, dy, dz = bx - x, by - y, bz - z
        d3 = (dx * dx + dy * dy + dz * dz) ** 1.5
        b3 = (bx * bx + by * by + bz * bz) ** 1.5
        ax += mu_b * (dx / d3 - bx / b3)
        ay += mu_b * (dy / d3 - by / b3)
        az += mu_b * (dz / d3 - bz / b3)
    return ax, ay, az


def _rk4_step(t, s, dt):
    def deriv(tt, st):
        ax, ay, az = _accel_eci(tt, st[0], st[1], st[2])
        return (st[3], st[4], st[5], ax, ay, az)
    k1 = deriv(t, s)
    k2 = deriv(t + 0.5 * dt, [s[i] + 0.5 * dt * k1[i] for i in range(6)])
    k3 = deriv(t + 0.5 * dt, [s[i] + 0.5 * dt * k2[i] for i in range(6)])
    k4 = deriv(t + dt, [s[i] + dt * k3[i] for i in range(6)])
    return [s[i] + (dt / 6.0) * (k1[i] + 2 * k2[i] + 2 * k3[i] + k4[i]) for i in range(6)]


def _extend_clocks(samples):
    """Fill only a trailing clock outage, using up to six hours before it.

    SP3 positions can outlast the clocks. Use a contiguous history and bound
    extrapolation to one ELPO batch. Never treat zero as a missing value.
    """
    last = len(samples) - 1
    while last >= 0 and samples[last][4] is None:
        last -= 1
    if last < 0 or last == len(samples) - 1:
        return samples
    ref = samples[last][0]
    tail = []
    for i in range(last, -1, -1):
        t, _, _, _, clock = samples[i]
        if clock is None or t <= ref - 21600:
            break
        tail.append((t - ref, clock))
    if len(tail) < 12:
        return samples
    mean_t = sum(t for t, _ in tail) / len(tail)
    mean_c = sum(c for _, c in tail) / len(tail)
    variance = sum((t - mean_t) ** 2 for t, _ in tail)
    if not variance:
        return samples
    slope = sum((t - mean_t) * (c - mean_c) for t, c in tail) / variance
    out = samples[:last + 1]
    for t, x, y, z, _ in samples[last + 1:]:
        clock = mean_c + slope * (t - ref - mean_t) if t - ref <= 72 * 3600 else None
        out.append((t, x, y, z, clock))
    return out


def propagate_orbit(samples, target_end_s, step_s=300.0):
    """Extend an evenly spaced SP3 sample list forward to target_end_s via J2+J4+C22/S22+Sun/Moon RK4."""
    if len(samples) < 9 or samples[-1][0] >= target_end_s:
        return list(samples)
    # Initialize ECI state from the last 9 samples centered at index -5 for 8th-order central velocity.
    tail = samples[-9:]
    h = tail[1][0] - tail[0][0]
    eci = [_rot_z(x, y, z, _gmst_rad(t)) for t, x, y, z, _ in tail]
    t_init = tail[4][0]
    r0 = eci[4]
    v0 = [sum(_DIFF9[j] * eci[j][c] for j in range(9)) / h for c in range(3)]
    st = [r0[0], r0[1], r0[2], v0[0], v0[1], v0[2]]

    # Advance from t_init to samples[-1][0] first, then append new points up to target_end_s.
    t_cur = t_init
    while t_cur + 1e-6 < samples[-1][0]:
        dt = min(step_s, samples[-1][0] - t_cur)
        st = _rk4_step(t_cur, st, dt)
        t_cur += dt

    out = list(samples)
    while t_cur + 1e-6 < target_end_s:
        dt = min(step_s, target_end_s - t_cur)
        st = _rk4_step(t_cur, st, dt)
        t_cur += dt
        xe, ye, ze = _rot_z(st[0], st[1], st[2], -_gmst_rad(t_cur))
        out.append((t_cur, xe, ye, ze, None))
    return _extend_clocks(out)


def _rinex_to_svid(kind, key):
    sys_c, prn = key[0], int(key[1:])
    if kind == "gps":
        if sys_c == "G" and 1 <= prn <= 32:
            return prn
        if sys_c == "R" and 1 <= prn <= 24:
            return 64 + prn
        return None
    if kind == "gal" and sys_c == "E" and 1 <= prn <= 36:
        return 100 + prn
    if kind == "bds" and sys_c == "C" and 1 <= prn <= 54:
        return 200 + prn
    return None


def build_container_from_sp3(sp3_data, kind, first_hour, *, svids=None, propagate_72h=True):
    """Build a 72-hour ELPO container. Explicit svids override GAL fit screening."""
    if first_hour % 6 != 0:
        raise ValueError("first_hour must be a multiple of 6")
    t_start = first_hour * 3600.0
    t_end = (first_hour + 72) * 3600.0

    # Map available SP3 satellites for this constellation.
    by_svid = {}
    for key, samps in sp3_data.items():
        svid = _rinex_to_svid(kind, key)
        if svid is not None and len(samps) >= 12:
            by_svid[svid] = sorted(samps, key=lambda r: r[0])

    if kind == "gps":
        header = ()
        slot_ids = elpo.GR
    else:
        chosen = sorted(svids) if svids is not None else sorted(by_svid.keys())
        if not chosen:
            raise ValueError(f"no {kind} satellites found in SP3 input")
        header = elpo.build_header(kind, chosen)
        slot_ids = elpo.slots(kind, header)

    # Extend trajectories to 72h if requested.
    extended = {}
    propagated = set()
    clock_extensions = []
    for svid in slot_ids:
        samps = by_svid.get(svid)
        if not samps:
            continue
        if propagate_72h:
            original = samps
            if samps[-1][0] < t_end:
                samps = propagate_orbit(samps, t_end, step_s=300.0)
                propagated.add(svid)
            else:
                samps = _extend_clocks(samps)
            if any(old[4] is None and new[4] is not None for old, new in zip(original, samps)):
                clock_extensions.append(svid)
        extended[svid] = samps

    rows = []
    residuals = {}
    excluded = {}
    for seg_idx in range(12):
        gh = first_hour + 6 * seg_idx
        seg_t0 = gh * 3600.0
        seg_t1 = seg_t0 + 21600.0
        toe_s = (gh * 3600) % 604800
        for svid in slot_ids:
            samps = extended.get(svid)
            seg_pts = []
            if samps:
                seg_pts = [
                    (t - seg_t0, x, y, z, c)
                    for t, x, y, z, c in samps
                    if seg_t0 - 1.0 <= t <= seg_t1 + 1.0
                ]
            if len(seg_pts) >= 12 and sum(pt[4] is not None for pt in seg_pts) >= 2:
                ep, rms, _ = fit_kepler_6h(seg_pts, toe_s, kind)
                ep["svid"] = svid
                ep["gps_hour"] = gh
                ep["healthy"] = True
                row = elpo.encode_kepler(kind, ep, seg_idx=seg_idx)
                rows.append(row)
                residuals.setdefault(svid, []).append(rms)
                # A single bitmap covers all 12 windows. Screen the actual
                # quantized orbit, regardless of PRN or eccentricity.
                if kind == "gal" and svids is None:
                    decoded = elpo.decode_kepler(kind, row)
                    peak = max(math.dist(elpo.eval_kepler_ecef(decoded, pt[0], kind), pt[1:4])
                               for pt in seg_pts)
                    if peak > _GAL_MAX_FIT_M:
                        excluded[svid] = max(excluded.get(svid, 0.0), peak)
            else:
                rows.append(elpo.encode_kepler(
                    kind, {"svid": svid, "gps_hour": gh, "healthy": False}, seg_idx=seg_idx
                ))

    if excluded:
        slot_ids = tuple(s for s in slot_ids if s not in excluded)
        if not slot_ids:
            raise ValueError(f"no Galileo satellites passed the {_GAL_MAX_FIT_M:g} m fit screen")
        header = elpo.build_header(kind, slot_ids)
        rows = [row for row in rows if row[0] >> 24 not in excluded]
    fit_rms = [rms for s in slot_ids for rms in residuals.get(s, ())]
    container = elpo.Container(kind, header, first_hour, tuple(rows))
    raw = container.encode()
    # Self-verify container integrity.
    verified = elpo.inspect(raw, kind)
    fit_rms.sort()
    stats = {
        "kind": kind,
        "first_hour": first_hour,
        "size": len(raw),
        "slots": len(slot_ids),
        "healthy_segments": len(fit_rms),
        "unhealthy_segments": len(rows) - len(fit_rms),
        "excluded_fit_peak_m": {str(s): round(peak, 3) for s, peak in excluded.items()},
        "extended_sp3_clock_svids": clock_extensions,
        "propagated_svs": len(propagated.intersection(slot_ids)),
        "fit_rms_p50_m": round(fit_rms[len(fit_rms) // 2], 3) if fit_rms else None,
        "fit_rms_max_m": round(fit_rms[-1], 3) if fit_rms else None,
        "continuity": elpo.audit_continuity(verified),
        "sp3_audit": elpo.audit_against_sp3(verified, sp3_data),
    }
    return verified, stats


def main():
    parser = argparse.ArgumentParser(description="Encode 72h ELPO .arh files from SP3 orbit files.")
    parser.add_argument("--sp3", type=Path, action="append", required=True, help="Input SP3 or SP3.gz file (repeatable)")
    parser.add_argument("--first-hour", type=int, required=True, help="Start GPS hour (multiple of 6)")
    parser.add_argument("--kinds", nargs="+", default=["gps", "gal", "bds"], choices=tuple(elpo.EXPORTS))
    parser.add_argument("--out-dir", type=Path, required=True, help="Output directory for .arh files")
    parser.add_argument("--no-propagate", action="store_true", help="Do not propagate beyond SP3 end")
    args = parser.parse_args()

    merged_sp3 = {}
    for path in args.sp3:
        parsed = elpo.parse_sp3(path)
        for key, vals in parsed.items():
            merged_sp3.setdefault(key, []).extend(vals)
    for key in list(merged_sp3):
        # Deduplicate by timestamp.
        by_t = {row[0]: row for row in merged_sp3[key]}
        merged_sp3[key] = [by_t[t] for t in sorted(by_t)]

    args.out_dir.mkdir(parents=True, exist_ok=True)
    report = {}
    for kind in args.kinds:
        try:
            container, stats = build_container_from_sp3(
                merged_sp3, kind, args.first_hour, propagate_72h=not args.no_propagate
            )
        except ValueError as exc:
            report[kind] = {"skipped": str(exc)}
            continue
        out_path = args.out_dir / elpo.EXPORTS[kind]
        out_path.write_bytes(container.encode())
        stats["output"] = str(out_path)
        report[kind] = stats
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
