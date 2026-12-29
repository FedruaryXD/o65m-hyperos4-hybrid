# ELPO stock vs synthesis · o65m 3.110.078 · 2026-12-29

**Findings.** Feedback #34 omits E14/E18 and all C01–C05. Its usable orbits agree with the lab's GPST convention. Three changes address demonstrated differences in empty records, Galileo fit quality and the C34 clock. **The main remaining risk is prediction drift.** After the input SP3 ends, the two forecasts diverge by up to 2.077 km. This offline comparison cannot establish receiver acceptance or absolute accuracy.

## Coverage and method

Stock starts at GPS hour **411816** (Dec 29 00:00 GPST), lab at **411828** (12:00). The intersection is [411828, 411888), ending Jan 1 00:00 GPST. Stock segments 2–11 match lab 0–9. All six files pass length, order, XOR and byte round-trip checks. Lab file and cached GFZ/WHU hashes match the supplied manifest.

| System | Stock / lab slots | Shared rows | Empty in stock | Empty in lab | Usable pairs |
|---|---:|---:|---|---|---:|
| GPS G01–32 | 32 / 32 | 320 | G06 G21 | G01 | 290 |
| GLONASS R01–24 | 24 / 24 | 240 | R04 R08 R23 | — | 210 |
| Galileo | 28 / 28 | 260 | E04 E09 E11 E12 E19 | — | 210 |
| BeiDou | 32 / 35 | 310 | C07 C13 | — | 290 |

Each empty SV stays empty for all 12 segments. “Empty” means no usable orbit in this file. It does not establish spacecraft health. Absent bitmap entries have no row at all.

- **BeiDou C01–54** — stock C06–14, C19–39, C41–42. Lab C01–04, C06–14, C19–23, C25–39, C41–42. Stock alone has C24. Neither has C05, C15–18, C40 or C43–54.
- **Galileo E01–36** — stock E02–13, E15–16, E19, E21, E23, E25–34, E36. Lab replaces E28 and E32 with E14 and E18. No stock eccentric-orbit fit or health flag exists for either.

Join on constellation, PRN and exact W0 GPS hour. Compare all 1,130 pairs including empty rows. For the 1,000 jointly usable pairs evaluate at 0, 300, …, 21,300 s, giving 72,000 samples. All usable toe and available toc fields equal segment GPST seconds of week. Tables use sorted indices floor(0.50 N), floor(0.95 N), N−1, as in the lab. Distance is the ECEF Euclidean norm. Clock differences are absolute differences of af0 + af1 × t in ns, with no additional signal biases or relativistic terms.

## Supplied files · p50 / p95 / max

| System | 3D position (m) | Clock (ns) | First 24 h position (m) | Following 36 h position (m) |
|---|---|---|---|---|
| G | 60.987 / 908.063 / 1719.685 | 3.725 / 22.762 / 35.949 | 3.782 / 8.436 / 13.837 | 255.097 / 1027.793 / 1719.685 |
| R | 57.754 / 999.381 / 1811.652 | 10.710 / 40.458 / 96.672 | 3.242 / 12.080 / 20.466 | 261.030 / 1172.958 / 1811.652 |
| E | 76.256 / 932.792 / 1635.816 | 10.268 / 46.733 / 96.905 | 3.028 / 7.707 / 12.975 | 312.695 / 1055.207 / 1635.816 |
| C | 105.526 / 1033.871 / 2076.931 | 56.147 / 173.924 / 941483.071 | 4.543 / 13.317 / 22.788 | 357.906 / 1124.025 / 2076.931 |

The first four shared segments have direct SP3 coverage. The next six use the lab's RK4 extension. Segment medians below show the break at 411852. Small boundary jumps only measure smoothness. The two ELPO products are predictions, and the generating SP3 cannot independently validate the lab's extrapolation.

| GPS hour | G m | R m | E m | C m |
|---:|---:|---:|---:|---:|
| 411828 | 3.119 | 2.593 | 2.948 | 2.996 |
| 411834 | 3.829 | 3.127 | 3.051 | 5.068 |
| 411840 | 4.054 | 3.603 | 2.949 | 4.136 |
| 411846 | 4.631 | 4.391 | 3.181 | 6.650 |
| 411852 | 44.906 | 47.463 | 47.641 | 52.827 |
| 411858 | 231.497 | 218.964 | 235.202 | 277.794 |
| 411864 | 256.036 | 275.552 | 243.866 | 296.456 |
| 411870 | 439.212 | 381.758 | 385.602 | 501.897 |
| 411876 | 539.419 | 612.669 | 566.109 | 682.446 |
| 411882 | 688.424 | 643.020 | 694.362 | 810.681 |

### Time, frame and clocks

- **BeiDou.** W16[31:16] and W7[30:16] both give toe in 32 s units. At 411828 both products give 216000 s. In the first 24 h, moving only stock's evaluation time by −14 / +14 s raises median separation from 4.543 m to 39619.508 / 39621.452 m. Moving only M0 by −14 times corrected mean motion gives 52904.791 m. Wrapped absolute ΔM0 divided by mean motion has median 0.421 s. With the coupled perigee angle included, Δ(M0 + ω) gives 0.001 / 0.004 / 0.008 s. No BDT shift is warranted. Shifting the clock alone by 14 s changes it by only 0.071 ns median, 0.357 ns max, below inter-product scatter. The clock polynomial alone cannot resolve the time scale.
- **GEO.** Stock has no GEO example in C01–05. Lab C01–04 use ordinary Kepler ECEF with the near-equatorial fit constraint. Against 1,152 WHU samples this gives 0.594 / 1.661 / 6.131 m. Applying an extra ±5° x tilt between opposite Earth z rotations at ±Ωₑt gives ~1,851 km median. This rules out adding a tilt to these coefficients. Stock receiver GEO behavior remains untested.
- **GLONASS.** For the first 24 h stock time shifts −18, +18 and +10782 s give medians 60789.716, 60784.794 and 31917614.832 m, versus 3.242 m at GPST. Mean stock minus lab XYZ is (+0.068, +0.066, −0.011) m. No gross time or frame rotation is indicated. Meter-level orbit differences cannot distinguish a particular PZ-90 realization from WGS-84 or justify a datum transform.
- **Clock sign and scale.** First-day median absolute differences G/R/E/C are 2.726 / 9.779 / 8.475 / 35.232 ns. Reversing one sign gives 674795 / 157718 / 556934 / 1380088 ns rounded. The existing af0/af1 scales (powers of two G,R −31/−43, E −34/−46, C −33/−50) are consistent with the data. C34 is the exception discussed below.

## Binary evidence

Headers are plain little-endian uint32 values in W0–W17 order, with W17 the XOR. GPS/GLONASS has no header. W1 and W4 form the bitmap. The extra nonzero BeiDou header words W2, W3 and W5–8 lack an established meaning. The lab keeps these zero on new products and preserves existing headers on container round trips.

```text
C stock ff000003 fffc3fe0 1201fe00 3600fc00 0000037f 000648b3 00000086 e5321f2e 02fdfdfd
        00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 c334947a
C lab   ff000003 ff7c3fef 00000000 00000000 0000037f 00000000 00000000 00000000 00000000
        00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 007c3c93
E stock fe000000 ff54dffe 00000000 00000000 0000000b 00000000 00000000 00000000 00000000
        00000000 00000000 00000000 00000000 00000000 00000000 ffff0800 00000000 feabd7f5
E lab   fe000000 7756fffe 00000000 00000000 0000000b 00000000 00000000 00000000 00000000
        00000000 00000000 00000000 00000000 00000000 00000000 ffff0800 00000000 76a9f7f5
```

**Unequal word counts** for the original 20,340 word pairs, checked on disk and after unmasking. Every pairwise XOR was identical in both passes. Matched SVIDs cancel the same mask on W2–13, and twelve mask applications leave W17 unchanged. The replay tool also emits the OR of the per-pair XORs at each word to identify every differing bit.

```text
W    0   1   2   3   4   5   6   7   8   9  10  11  12  13  14  15  16  17
G    0 310 145 318 319 302 319 310 320 320 320 317 320 320 320 190 312 320
R    0 221 139 236 238 220 238 238 240 240 240 240 240 238 240  30 240 240
E    0 240  50 260 259 233 260 260 260 260 260 259 259 260 260 239 250 260
C    0 303 310 309 310 307 310 296 310 310 310 309 306 304 310 307  20 310
```

### Interpretation after unmasking

| Words | Observations across the files |
|---|---|
| W1–6 | G/R/E W1 & FFFFC000 = 00280000. W2 and W5 high halves hold toe/toc in 16 s units. W2 low is zero on E, af1 on G/R. W3–6 carry rates and harmonics. C W1 & FFF00000 = 0A000000. W2–6 carry harmonics and clock, with W5[22] set on empty C rows and W5[31:23] zero. |
| W7 | Bit 31 tracks orbit presence in all systems. G/R bits 30–22 zero, low 22 af0. E low 31 af0. C bits 30–16 repeat toe, bits 15–14 zero, low 14 inclination rate. |
| W8 | High byte is the zero-based file segment index. All 1,130 matches differ by two here. Bits 23–16 are FF for every usable orbit, 00 for every stock empty row. No varying broadcast IODE is evident. Low 16 are node rate. |
| W9–14 | Full fields M0, e, √a, Ω0, i0, ω. Small changes to e and ω can change many bits of M0 without a large position change. |
| W15 | G/R/E low byte 1C, bit 30 marks empty. G bit 29 is set on G01,03,04,06,08–11,14,18,21,23–28,30,32 throughout stock and clear throughout supplied lab. E bits 28–8 encode signed af1. C low 16 are 5C1C except stock C09/C10 use 581C. |
| W16 | G/R/E low 12 = 015. Bits 15–12 are zero on G/E and encode k+8 on populated R. C low 16 zero, high 16 toe/32. |

R01–24 stock k in order, with a dash for nibble zero, are `+1 −4 +5 — +1 −4 +5 — −2 −7 0 −1 −2 −7 0 −1 +4 −3 +3 +2 +4 −3 — +2`. **210/210** jointly populated R rows agree, including k=0 (nibble 8). Lab supplies +6, +6 and +3 for R04, R08 and R23 where stock is empty. Their live assignments cannot be verified here.

The high half of W16 (G/R/E) or W15 (C) varies across stock SVs and hours. Even healthy R01 has FFFF in the first four segments. It is unsafe to interpret this field alone as health. Stock has 19 / 22 / 39 / 65 distinct values among jointly usable G/R/E/C rows. Lab uses 0002 for new usable records. The patch preserves observed auxiliary values, GPS bit 29, BeiDou bit 10, FDMA and segment index across edits. SP3 supplies no evidence for assigning these variable flags to new predictions. No date-specific roster or auxiliary table was copied.

## Fixes and controlled verification

**Wire encoding.** Empty slots now clear W8[23:16] and FDMA, use auxiliary FFFF for segments 0–3 and 0000 thereafter, and default to stock's GPS empty W15 = 6000001C. Explicit tail overrides remain available. The decoder respects the observed empty flags even if a stale √a remains.

| Check on overlapping stock rows | Before | After |
|---|---:|---:|
| Fresh empty rows, using only SV, hour, segment and empty state | 0/120 | 120/120 |
| Exact decoded-field re-encode G / R / E / C | 2 / 0 / 10 / 3 | 320 / 240 / 260 / 310 |
| Exact decoded-field re-encode total, including checksum | 15/1130 | 1130/1130 |

The old encoder was given the correct segment index. The new encoder also reproduces **1392/1392** stock data records across all 72 h. This checks field preservation. Independent synthesis still produces different predictions and metadata.

**C34.** WHU has 288 earlier clocks, then 288 missing values spanning the lab input day. The old code fit no clock, encoded af0=af1=0 and marked all 12 rows healthy. The SP3 audit silently had zero C34 clock comparisons. With propagation enabled the encoder now extrapolates the last contiguous clock history (up to 6 h, at least 12 samples, horizon 72 h). An unsupported segment with fewer than two clock values is left empty. At GPS hour 411828 the decoded af0 is now 941500.417 ns versus stock 941483.071 ns. WHU lacks an independent clock reference here.

| Absolute clock difference vs stock (ns) | Before p50 / p95 / max | After p50 / p95 / max |
|---|---|---|
| C34, 720 samples | 941282.784 / 941463.552 / 941483.071 | 60.536 / 99.563 / 103.779 |
| All common usable BeiDou, 20,880 samples | 56.147 / 173.924 / 941483.071 | 54.388 / 152.674 / 226.722 |

**Galileo.** E14 e=0.170490–0.170535 and E18 e=0.170322–0.170362. Their largest supplied SP3 residuals are 63.208 m at 411828 and 66.490 m at 411834, both at t=0. The corresponding unquantized six-hour fits already miss those samples by 63.217 and 66.498 m. Repeating with all 73 samples and up to 60 iterations gives 66.232 and 70.068 m there. Across the 24 windows, quantization and local refit differences together move positions by at most 0.126 m on the 300 s grid. The dominant error is the six-hour model fit on these eccentric arcs. Independent window fits impose no shared endpoint constraint. E18 at the 411870→411876 join accounts for 73.164 m.

Automatic Galileo selection now excludes an SV from the whole bitmap if any decoded window misses a fit sample by over **25 m**, including the endpoint. This is a lab quality choice between the observed populations, not a Xiaomi threshold. Only E14 and E18 fail (68.141 and 70.521 m peaks including propagated samples). Explicit `svids` retains the research override. The resulting 26-slot file is 22,536 B. This improves the retained population by excluding bad fits, without improving the two eccentric fits themselves.

| Same-host replay | Before | After |
|---|---|---|
| Galileo SP3 p50 / p95 / max (m) | 0.538 / 3.195 / 66.490 | 0.502 / 1.490 / 5.835 |
| Galileo join p50 / p95 / max (m) | 2.363 / 55.839 / 73.164 | 2.270 / 3.930 / 6.489 |

**Control.** Refit both revisions locally from identical, hash-checked SP3 files. Original local output diverges slightly from the supplied binaries (e.g. supplied Galileo SP3 median 0.536 m). Among retained records only G01 W8/W15 and later W16, C34 W3/W4 and their checksums changed between local runs. All jointly usable positions are identical before and after. Local stock-relative position triples match the supplied table except R p50 57.732 and E p50 76.294 m on both revisions. G/R/E clock triples are unchanged. Neither E14 nor E18 enters those stock-relative comparisons.

## Reproduction

From the repository root, the optional replay reads the cached `gfz_202636212.gz` and `whu_202636212.gz` and regenerates in memory. Omit the last option for just the supplied-file comparison. JSON includes per-SV and per-hour metrics, headers, SHA-256 hashes and all 18 bit masks.

```sh
python3 -m ephemeris_lab.audit_stock ../stock_elpo_34 \
  "$HOME/redmiwatch5esim/elpo-lab-test-batch" \
  --replay "$HOME/redmiwatch5esim/artifacts/gnss-lab-v2/review/replay"
```

The replay numbers above use macOS Python 3.9.6. For the full suite use Python 3.10+ because existing `fit.py` uses `zip(strict=True)`. Python 3.15.3 passed 27 tests and Node passed all 3 worker tests.
