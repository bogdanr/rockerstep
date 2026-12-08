#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Part of Rockerstep. The generated data files keep the licences of their sources: see data/LICENSES.md.
"""Build the Rockerstep sky catalogue from pinned upstream sources.

Writes minified UTF-8 JSON to --out (default: data/catalog next to this tools/ folder):

  stars.json      HYG v4.1 stars with V <= 6.5 (Sun excluded), brightest first
  dso.json        OpenNGC objects (NGC, IC and addendum; Dup and NonEx rows dropped) with their
                  Messier, Caldwell and Herschel 400 membership
  dso_alias.json  designations that are not row ids (the dropped OpenNGC duplicate rows, a few
                  cross-identifications) -> id of the row in dso.json
  lines.json      d3-celestial constellation stick figures and label positions

Every source is pinned to a git commit and checked against a SHA-256 hash. Raw downloads go to
--cache and are reused on later runs. A validation report is printed at the end; the exit status
is 1 if a hard check fails.

Python 3.8+, standard library only. See data/tools/README.md.
"""

import argparse
import csv
import gzip
import hashlib
import json
import math
import os
import re
import statistics
import sys
import time
import urllib.request

# ------------------------------------------------------------------------------------------------
# Pinned sources
# ------------------------------------------------------------------------------------------------

OPENNGC_VERSION = "v20260501"                                # newest OpenNGC release (2026-05-01)
OPENNGC_COMMIT = "36cb178a0f69dba8bfc03a99c10512831edf1c6b"   # commit of tag v20260501
HYG_VERSION = "v4.1"
HYG_COMMIT = "c7f7f883fe678cc7680169a50ccd7dcc49b060ce"       # main, 2025-02-14 (hyg/CURRENT = v4.1)
D3_COMMIT = "7e720a3de062059d4c5400a379146a601d9010e0"        # master, 2022-07-05

_GH = "https://raw.githubusercontent.com/"
SOURCES = {
    # key: (url, sha256 of the file)
    "ngc": (_GH + "mattiaverga/OpenNGC/" + OPENNGC_COMMIT + "/database_files/NGC.csv",
            "840fe0c9ee1332e551b2e722a0e92726cd7b157914a3d2177602832aadd3aa9e"),
    "addendum": (_GH + "mattiaverga/OpenNGC/" + OPENNGC_COMMIT + "/database_files/addendum.csv",
                 "1d8f0914e643ada325a5a94d88d8fefad6a4937a2f77cc34f21483af22b11983"),
    "hyg": (_GH + "astronexus/HYG-Database/" + HYG_COMMIT + "/hyg/CURRENT/hygdata_v41.csv",
            "d9f69fd86bbf90a4e4d52b4c5c53eacfa6dfc0bfdef85bfd94f095e0bebe4ebd"),
    "con_lines": (_GH + "ofrohn/d3-celestial/" + D3_COMMIT + "/data/constellations.lines.json",
                  "294f66bef5d5cf50b1e17f16d2efa1d97a15131612c68dd935adef6e7373e13c"),
    "con_names": (_GH + "ofrohn/d3-celestial/" + D3_COMMIT + "/data/constellations.json",
                  "ab4ae692027cbc042c0d6791a84456a65eb7c55656107fd00c58ff6e55d4d8b2"),
    # Validation only (not copied into the outputs): SEDS Messier positions packaged by d3-celestial.
    "messier_check": (_GH + "ofrohn/d3-celestial/" + D3_COMMIT + "/data/messier.json",
                      "b576a9ef2ff1e3e81af49779c76ceecdf1e2f88b7bd7d21736fa9d590c9cb2b4"),
}

USER_AGENT = "catalog-build-script/1.0 (python-urllib)"
STAR_MAG_LIMIT = 6.5

# ------------------------------------------------------------------------------------------------
# Embedded lists (so a rebuild does not depend on scraping web pages)
# ------------------------------------------------------------------------------------------------

# Caldwell catalogue (Patrick Moore, Sky & Telescope, December 1995): number -> object.
# Transcribed from the SEDS list http://www.messier.seds.org/xtra/similar/caldwell.html and checked
# entry by entry against Wikipedia "Caldwell catalogue" (both retrieved 2026-12-08). They agree on
# all 109 entries except C89: the original list printed "NGC 6067" (SEDS copies it) but describes
# the S Normae Cluster, which is NGC 6087 (Wikipedia, and every modern list). We use NGC 6087.
# C33 is listed as "NGC 6992/5" and C49 as "NGC 2237-9": we use the first number of each.
# The four objects without an NGC/IC number are rows of the OpenNGC addendum, whose ids are their
# Caldwell numbers: C9 = Sh2-155 Cave Nebula, C14 = Double Cluster (NGC 869 + NGC 884; the
# addendum row is the pair, the two clusters stay separate rows), C41 = Hyades (Mel 25),
# C99 = Coalsack.
CALDWELL = {
    1: "NGC 188", 2: "NGC 40", 3: "NGC 4236", 4: "NGC 7023", 5: "IC 342",
    6: "NGC 6543", 7: "NGC 2403", 8: "NGC 559", 9: "C 9", 10: "NGC 663",
    11: "NGC 7635", 12: "NGC 6946", 13: "NGC 457", 14: "C 14", 15: "NGC 6826",
    16: "NGC 7243", 17: "NGC 147", 18: "NGC 185", 19: "IC 5146", 20: "NGC 7000",
    21: "NGC 4449", 22: "NGC 7662", 23: "NGC 891", 24: "NGC 1275", 25: "NGC 2419",
    26: "NGC 4244", 27: "NGC 6888", 28: "NGC 752", 29: "NGC 5005", 30: "NGC 7331",
    31: "IC 405", 32: "NGC 4631", 33: "NGC 6992", 34: "NGC 6960", 35: "NGC 4889",
    36: "NGC 4559", 37: "NGC 6885", 38: "NGC 4565", 39: "NGC 2392", 40: "NGC 3626",
    41: "C 41", 42: "NGC 7006", 43: "NGC 7814", 44: "NGC 7479", 45: "NGC 5248",
    46: "NGC 2261", 47: "NGC 6934", 48: "NGC 2775", 49: "NGC 2237", 50: "NGC 2244",
    51: "IC 1613", 52: "NGC 4697", 53: "NGC 3115", 54: "NGC 2506", 55: "NGC 7009",
    56: "NGC 246", 57: "NGC 6822", 58: "NGC 2360", 59: "NGC 3242", 60: "NGC 4038",
    61: "NGC 4039", 62: "NGC 247", 63: "NGC 7293", 64: "NGC 2362", 65: "NGC 253",
    66: "NGC 5694", 67: "NGC 1097", 68: "NGC 6729", 69: "NGC 6302", 70: "NGC 300",
    71: "NGC 2477", 72: "NGC 55", 73: "NGC 1851", 74: "NGC 3132", 75: "NGC 6124",
    76: "NGC 6231", 77: "NGC 5128", 78: "NGC 6541", 79: "NGC 3201", 80: "NGC 5139",
    81: "NGC 6352", 82: "NGC 6193", 83: "NGC 4945", 84: "NGC 5286", 85: "IC 2391",
    86: "NGC 6397", 87: "NGC 1261", 88: "NGC 5823", 89: "NGC 6087", 90: "NGC 2867",
    91: "NGC 3532", 92: "NGC 3372", 93: "NGC 6752", 94: "NGC 4755", 95: "NGC 6025",
    96: "NGC 2516", 97: "NGC 3766", 98: "NGC 4609", 99: "C 99", 100: "IC 2944",
    101: "NGC 6744", 102: "IC 2602", 103: "NGC 2070", 104: "NGC 362", 105: "NGC 4833",
    106: "NGC 104", 107: "NGC 6101", 108: "NGC 4372", 109: "NGC 3195",
}

# Used only if the pinned OpenNGC addendum lacks one of the non-NGC/IC Caldwell objects (it has all
# four in v20260501). Values equal the v20260501 addendum rows (positions from SIMBAD, C14 the
# midpoint of NGC 869/884). id -> (type, ra_deg, dec_deg, major_axis_arcmin, con, name), J2000.
CALDWELL_FALLBACK = {
    "C 9": ("HII", 344.475, 62.5183, 50, "Cep", "Cave Nebula"),
    "C 14": ("*Ass", 35.175, 57.1375, 50, "Per", "Double Cluster"),
    "C 41": ("OCl", 66.725, 15.8667, 329, "Tau", "Hyades"),
    "C 99": ("DrkN", 187.8292, -63.7433, None, "Cru", "Coalsack Nebula"),
}

# Extra search aliases for addendum rows whose id is only a Caldwell number.
EXTRA_ALIASES = {"Sh2-155": "C 9", "Mel 25": "C 41"}

# Herschel 400 (Ancient City Astronomy Club, 1980) as used by the Astronomical League's Herschel 400
# Observing Program: the AL list in NGC order,
# https://www.astroleague.org/wp-content/uploads/2022/02/h400lstn.pdf (retrieved 2026-12-08).
# Cross-checked against the AL lists in constellation and Tirion-chart order (h400lstc.pdf,
# h400lstt.pdf) and Wikipedia "Herschel 400 Catalogue": the same 400 numbers (Wikipedia merges
# 650/651, 2371/2372 and 4038/4039 into one row each). The AL notes that its printed manual has
# NGC 1750 where the web list has NGC 7814 and accepts either; we use the web list (NGC 7814).
H400_NGC = [int(n) for n in """
40 129 136 157 185 205 225 246 247 253 278 288 381 404 436 457 488 524 559 584 596 598 613 615
637 651 654 659 663 720 752 772 779 869 884 891 908 936 1022 1023 1027 1052 1055 1084 1245 1342
1407 1444 1501 1502 1513 1528 1535 1545 1647 1664 1788 1817 1857 1907 1931 1961 1964 1980 1999
2022 2024 2126 2129 2158 2169 2185 2186 2194 2204 2215 2232 2244 2251 2264 2266 2281 2286 2301
2304 2311 2324 2335 2343 2353 2354 2355 2360 2362 2371 2372 2392 2395 2403 2419 2420 2421 2422
2423 2438 2440 2479 2482 2489 2506 2509 2527 2539 2548 2567 2571 2613 2627 2655 2681 2683 2742
2768 2775 2782 2787 2811 2841 2859 2903 2950 2964 2974 2976 2985 3034 3077 3079 3115 3147 3166
3169 3184 3190 3193 3198 3226 3227 3242 3245 3277 3294 3310 3344 3377 3379 3384 3395 3412 3414
3432 3486 3489 3504 3521 3556 3593 3607 3608 3610 3613 3619 3621 3626 3628 3631 3640 3655 3665
3675 3686 3726 3729 3810 3813 3877 3893 3898 3900 3912 3938 3941 3945 3949 3953 3962 3982 3992
3998 4026 4027 4030 4036 4038 4041 4051 4085 4088 4102 4111 4143 4147 4150 4151 4179 4203 4214
4216 4245 4251 4258 4261 4273 4274 4278 4281 4293 4303 4314 4346 4350 4361 4365 4371 4394 4414
4419 4429 4435 4438 4442 4448 4449 4450 4459 4473 4477 4478 4485 4490 4494 4526 4527 4535 4536
4546 4548 4550 4559 4565 4570 4594 4596 4618 4631 4636 4643 4654 4656 4660 4665 4666 4689 4697
4698 4699 4725 4753 4754 4762 4781 4800 4845 4856 4866 4900 4958 4995 5005 5033 5054 5195 5248
5273 5322 5363 5364 5466 5473 5474 5557 5566 5576 5631 5634 5676 5689 5694 5746 5846 5866 5897
5907 5982 6118 6144 6171 6207 6217 6229 6235 6284 6287 6293 6304 6316 6342 6355 6356 6369 6401
6426 6440 6445 6451 6514 6517 6520 6522 6528 6540 6543 6544 6553 6568 6569 6583 6624 6629 6633
6638 6642 6645 6664 6712 6755 6756 6781 6802 6818 6823 6826 6830 6834 6866 6882 6885 6905 6910
6934 6939 6940 6946 7000 7006 7008 7009 7044 7062 7086 7128 7142 7160 7209 7217 7243 7296 7331
7380 7448 7479 7510 7606 7662 7686 7723 7727 7789 7790 7814
""".split()]

# Messier numbers come from OpenNGC's M column, except M102: OpenNGC (following NED) has M102 only
# as a duplicate of M101. We use the identification of SEDS, the Astronomical League Messier list
# and most planetarium programs: M102 = NGC 5866 (Spindle Galaxy).
MESSIER_OVERRIDE = {102: "NGC 5866"}

# HYG v4.1 `proper` values that are not IAU WGSN star names (checked against the IAU Catalogue of
# Star Names, IAU-CSN edition 2022-04-04). Also dropped by rule: Gould numbers ("82 G. Eri") and the
# unofficial "<name> B" secondaries that HYG 4.1 added (e.g. "Albireo B").
NON_IAU_NAMES = {"Cih", "Graffias", "Groombridge 1830", "p Eridani", "Ras Elased Australis"}

# d3-celestial label names that differ from the IAU constellation names.
CON_NAME_FIX = {"Corona Austrina": "Corona Australis"}

GREEK = {
    "Alp": "α", "Bet": "β", "Gam": "γ", "Del": "δ", "Eps": "ε", "Zet": "ζ", "Eta": "η",
    "The": "θ", "Iot": "ι", "Kap": "κ", "Lam": "λ", "Mu": "μ", "Nu": "ν", "Xi": "ξ",
    "Omi": "ο", "Pi": "π", "Rho": "ρ", "Sig": "σ", "Tau": "τ", "Ups": "υ", "Phi": "φ",
    "Chi": "χ", "Psi": "ψ", "Ome": "ω",
}
SUPERSCRIPT = str.maketrans("0123456789", "⁰¹²³⁴⁵⁶⁷⁸⁹")

# Spot checks for the report, J2000: DSOs (label, ra_deg, dec_deg), stars (name, ra, dec, V).
SPOT_DSO = [("M31", 10.6847, 41.2690), ("M42", 83.8221, -5.3911), ("M45", 56.75, 24.1167),
            ("M13", 250.4235, 36.4613)]
SPOT_STARS = [("Polaris", 37.9529, 89.2641, 1.98), ("Vega", 279.2347, 38.7837, 0.03)]
SPOT_TOL_DEG = 0.05

# ------------------------------------------------------------------------------------------------
# Helpers
# ------------------------------------------------------------------------------------------------


def log(*args):
    print(*args, file=sys.stderr, flush=True)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def fetch(key, cache, offline, verify, report):
    """Return the local path of a pinned source, downloading it into the cache if needed."""
    url, want = SOURCES[key]
    os.makedirs(cache, exist_ok=True)
    path = os.path.join(cache, key + "_" + os.path.basename(url))
    got = sha256_file(path) if os.path.exists(path) else None
    if got is None or (verify and got != want):
        if offline:
            raise SystemExit("error: %s is missing or stale and --offline was given" % path)
        tmp = path + ".part"
        for attempt in range(1, 4):
            try:
                log("download", url)
                req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
                with urllib.request.urlopen(req, timeout=120) as r, open(tmp, "wb") as f:
                    for chunk in iter(lambda: r.read(1 << 20), b""):
                        f.write(chunk)
                break
            except OSError as e:
                log("  attempt %d failed: %s" % (attempt, e))
                if attempt == 3:
                    raise
                time.sleep(5 * attempt)
        got = sha256_file(tmp)
        if verify and got != want:
            os.remove(tmp)
            raise SystemExit("error: SHA-256 mismatch for %s\n  expected %s\n  got      %s"
                             % (url, want, got))
        os.replace(tmp, path)
    report.append("  %-13s %s" % (key, url))
    report.append("  %-13s sha256 %s%s" % ("", got, "" if got == want else "  (NOT the pinned hash)"))
    return path


def num(x, nd):
    """Round to nd decimals; integral values become ints so the JSON is shorter."""
    if x is None:
        return None
    v = round(x, nd)
    if v == int(v):
        return int(v)
    return v


def fnum(s):
    s = (s or "").strip()
    return float(s) if s else None


def ra_norm(deg):
    """Right ascension in degrees, rounded to 4 decimals, in [0, 360)."""
    v = round(deg % 360.0, 4)
    return num(0.0 if v >= 360.0 else v, 4)


def hms_to_deg(s):
    h, m, sec = s.strip().split(":")
    return 15.0 * (int(h) + int(m) / 60.0 + float(sec) / 3600.0)


def dms_to_deg(s):
    s = s.strip()
    sign = -1.0 if s.startswith("-") else 1.0
    d, m, sec = s.lstrip("+-").split(":")
    return sign * (int(d) + int(m) / 60.0 + float(sec) / 3600.0)


def sep_deg(ra1, dec1, ra2, dec2):
    """Great-circle separation in degrees (haversine)."""
    ra1, dec1, ra2, dec2 = map(math.radians, (ra1, dec1, ra2, dec2))
    s = (math.sin((dec2 - dec1) / 2) ** 2
         + math.cos(dec1) * math.cos(dec2) * math.sin((ra2 - ra1) / 2) ** 2)
    return math.degrees(2 * math.asin(min(1.0, math.sqrt(s))))


_ID_RE = re.compile(r"^(NGC|IC|[A-Za-z]+)(\d+)(.*)$")


def norm_id(name):
    """OpenNGC name -> display id: NGC0224 -> NGC 224, IC0080 NED01 -> IC 80 NED01, Mel022 -> Mel 22."""
    name = name.strip()
    m = _ID_RE.match(name)
    if not m:
        return name
    return "%s %d%s" % (m.group(1), int(m.group(2)), m.group(3))


def id_sort_key(i):
    m = re.match(r"^(\S+) (\d+)(.*)$", i)
    if not m:
        return (3, i, 0, "")
    cat, n, suffix = m.group(1), int(m.group(2)), m.group(3)
    rank = {"NGC": 0, "IC": 1}.get(cat, 2)
    return (rank, "" if rank < 2 else cat, n, suffix)


def dumps(obj):
    return json.dumps(obj, ensure_ascii=False, separators=(",", ":"), allow_nan=False)


# ------------------------------------------------------------------------------------------------
# Stars (HYG)
# ------------------------------------------------------------------------------------------------


def build_stars(path, rep, fails):
    all_names = set()
    picked = []
    with open(path, newline="", encoding="utf-8") as f:
        for d in csv.DictReader(f):
            if d["proper"]:
                all_names.add(d["proper"])
            if d["id"] == "0":          # the Sun
                continue
            mag = fnum(d["mag"])
            if mag is None or mag > STAR_MAG_LIMIT:
                continue
            picked.append((mag, int(d["id"]), d))
    picked.sort(key=lambda t: (t[0], t[1]))

    dropped_names, unknown_bayer = [], set()
    n_bayer = n_flam = n_named = n_no_pm = n_no_bv = 0
    fast = []
    rows = []
    for mag, _, d in picked:
        con = d["con"].strip()
        name = d["proper"].strip()
        if name and (name in NON_IAU_NAMES
                     or re.fullmatch(r"\d+ G\. [A-Z][a-z]{2}", name)
                     or (name.endswith(" B") and name[:-2] in all_names)):
            dropped_names.append(name)
            name = ""
        n_named += bool(name)
        desig = ""
        bayer = d["bayer"].strip()
        m = re.fullmatch(r"([A-Z][a-z]{1,2})(?:-(\d+))?", bayer)
        if bayer and m and m.group(1) in GREEK:
            desig = GREEK[m.group(1)] + (m.group(2) or "").translate(SUPERSCRIPT) + " " + con
            n_bayer += 1
        else:
            if bayer:
                unknown_bayer.add(bayer)
            if d["flam"].strip():
                desig = "%d %s" % (int(d["flam"]), con)
                n_flam += 1
        pmra, pmdec = fnum(d["pmra"]), fnum(d["pmdec"])
        if pmra is None or pmdec is None:
            n_no_pm += 1
        elif max(abs(pmra), abs(pmdec)) > 5000:
            fast.append("HIP %s %s (%.0f, %.0f)" % (d["hip"], d["proper"] or desig, pmra, pmdec))
        bv = fnum(d["ci"])
        n_no_bv += bv is None
        rows.append([
            ra_norm(float(d["ra"]) * 15.0),
            num(float(d["dec"]), 4),
            None if pmra is None else int(round(pmra)),
            None if pmdec is None else int(round(pmdec)),
            num(mag, 2),
            num(bv, 2),
            name,
            desig,
            int(d["hip"]) if d["hip"].strip() else 0,
            con,
        ])

    rep.append("  rows: %d (V <= %.1f, Sun excluded), V %.2f .. %.2f"
               % (len(rows), STAR_MAG_LIMIT, rows[0][4], rows[-1][4]))
    bins = [(-2, 1), (1, 2), (2, 3), (3, 4), (4, 5), (5, 6), (6, 6.5)]
    rep.append("  per V bin (lo < V <= hi): " + ", ".join(
        "%g..%g: %d" % (a, b, sum(1 for r in rows if a < r[4] <= b)) for a, b in bins))
    rep.append("  IAU names: %d; designations: Bayer %d, Flamsteed only %d, none %d"
               % (n_named, n_bayer, n_flam, len(rows) - n_bayer - n_flam))
    rep.append("  HYG names dropped as not IAU (%d): %s" % (len(dropped_names), ", ".join(dropped_names)))
    if unknown_bayer:
        rep.append("  WARN unknown Bayer codes (used Flamsteed instead): %s" % sorted(unknown_bayer))
    rep.append("  proper motion missing: %d; B-V missing: %d; |pm| > 5000 mas/yr: %s"
               % (n_no_pm, n_no_bv, ", ".join(fast) or "none"))
    # Close pairs: HYG lists some components of multiple stars separately (mostly Gliese "B"
    # components without a HIP number). Reported so the app can merge them where it matters.
    bands = {}
    for k, r in enumerate(rows):
        bands.setdefault(int((r[1] + 90) * 60), []).append(k)      # 1 arcmin dec bands
    close = []
    for k, r in enumerate(rows):
        b = int((r[1] + 90) * 60)
        for j in bands.get(b - 1, []) + bands.get(b, []) + bands.get(b + 1, []):
            if j > k and sep_deg(r[0], r[1], rows[j][0], rows[j][1]) < 30 / 3600.0:
                close.append((k, j))
    no_hip_close = sum(1 for k, j in close if rows[j][8] == 0 or rows[k][8] == 0)
    rep.append("  Hipparcos number missing (hip = 0): %d; star pairs closer than 30\": %d (%d involve a"
               " hip = 0 row)" % (sum(1 for r in rows if r[8] == 0), len(close), no_hip_close))
    rep.append("  e.g. " + "; ".join(
        "%s V%.2f + %s V%.2f %.0f\"" % (rows[k][6] or rows[k][7] or "HIP %d" % rows[k][8], rows[k][4],
                                       rows[j][6] or rows[j][7] or "HIP %d" % rows[j][8], rows[j][4],
                                       3600 * sep_deg(rows[k][0], rows[k][1], rows[j][0], rows[j][1]))
        for k, j in close[:6]))
    named = [r[6] for r in rows if r[6]]
    if len(named) != len(set(named)):
        fails.append("duplicate star names: %s" % sorted({n for n in named if named.count(n) > 1}))
    return {"v": 1, "src": "HYG " + HYG_VERSION,
            "fields": ["ra", "dec", "pmra", "pmdec", "mag", "bv", "name", "desig", "hip", "con"],
            "rows": rows}


# ------------------------------------------------------------------------------------------------
# Deep-sky objects (OpenNGC)
# ------------------------------------------------------------------------------------------------


def build_dso(paths, rep, fails):
    by_id, order = {}, []
    n_file = {}
    for p in paths:
        with open(p, newline="", encoding="utf-8") as f:
            for d in csv.DictReader(f, delimiter=";"):
                i = norm_id(d["Name"])
                if i in by_id:
                    raise SystemExit("error: OpenNGC name %s appears twice" % i)
                by_id[i] = d
                order.append(i)
                n_file[p] = n_file.get(p, 0) + 1
    dropped = {"Dup": 0, "NonEx": 0}
    keep = []
    for i in order:
        t = by_id[i]["Type"].strip()
        if t in dropped:
            dropped[t] += 1
        else:
            keep.append(i)
    rep.append("  OpenNGC rows: %d (%s); dropped Dup %d, NonEx %d; kept %d" % (
        len(order), ", ".join("%s %d" % (os.path.basename(p).split("_", 1)[-1], n) for p, n in n_file.items()),
        dropped["Dup"], dropped["NonEx"], len(keep)))

    # Messier numbers on kept rows.
    messier_home = {}
    for i in keep:
        mv = by_id[i]["M"].strip()
        if mv:
            m = int(mv)
            if m in messier_home:
                fails.append("M%d on two rows: %s, %s" % (m, messier_home[m], i))
            messier_home[m] = i

    def master_of(i, seen=()):
        """Kept row that row i stands for (itself, or what its Dup chain points to); None if none."""
        d = by_id.get(i)
        if d is None or i in seen:
            return None
        t = d["Type"].strip()
        if t == "NonEx":
            return None
        if t != "Dup":
            return i
        if d["NGC"].strip():
            tgt = norm_id("NGC" + d["NGC"].split(",")[0].strip())
        elif d["IC"].strip():
            tgt = norm_id("IC" + d["IC"].split(",")[0].strip())
        elif d["M"].strip():
            tgt = messier_home.get(int(d["M"]))
        else:
            return None
        return master_of(tgt, seen + (i,)) if tgt else None

    # Carry Messier numbers from Dup rows to the object they duplicate.
    notes = []
    for i in order:
        d = by_id[i]
        if d["Type"].strip() == "Dup" and d["M"].strip():
            m, tgt = int(d["M"]), master_of(i)
            if tgt is None:
                fails.append("Dup row %s with M%d has no master" % (i, m))
            elif messier_home.get(m) in (None, tgt):
                if m not in messier_home:
                    notes.append("M%d carried from Dup row %s to %s" % (m, i, tgt))
                messier_home[m] = tgt
            else:
                fails.append("Dup row %s says M%d but M%d is %s" % (i, m, m, messier_home[m]))
    for m, ref in MESSIER_OVERRIDE.items():
        tgt = master_of(ref)
        if tgt is None:
            fails.append("M%d override target %s not found" % (m, ref))
            continue
        old = messier_home.get(m)
        if old is not None and old != tgt:
            fails.append("M%d override %s conflicts with OpenNGC %s" % (m, tgt, old))
        messier_home[m] = tgt
        if by_id[tgt]["M"].strip():
            fails.append("M%d override target %s already is M%s" % (m, tgt, by_id[tgt]["M"]))
    messier_of = {}
    for m, i in messier_home.items():
        if i in messier_of:
            fails.append("%s has two Messier numbers: %d, %d" % (i, messier_of[i], m))
        messier_of[i] = m

    # Extra rows for Caldwell objects missing from OpenNGC (none with the pinned version).
    extra = {}
    for c, ref in CALDWELL.items():
        if master_of(ref) is None and ref in CALDWELL_FALLBACK:
            extra[ref] = CALDWELL_FALLBACK[ref]
            keep.append(ref)
            notes.append("C%d: %s not in OpenNGC, added an extra row" % (c, ref))

    def resolve(ref):
        return ref if ref in extra else master_of(ref)

    # Caldwell.
    caldwell_of, via = {}, []
    for c in range(1, 110):
        ref = CALDWELL.get(c)
        tgt = resolve(ref) if ref else None
        if tgt is None:
            fails.append("C%d (%s) not found in OpenNGC" % (c, ref))
            continue
        if tgt in caldwell_of:
            fails.append("C%d and C%d both map to %s" % (caldwell_of[tgt], c, tgt))
        caldwell_of[tgt] = c
        if tgt != ref:
            via.append("C%d %s -> %s" % (c, ref, tgt))
    if len(CALDWELL) != 109:
        fails.append("CALDWELL has %d entries, expected 109" % len(CALDWELL))

    # Herschel 400.
    h400_rows, h400_via = set(), []
    if len(H400_NGC) != 400 or len(set(H400_NGC)) != 400:
        fails.append("H400 list has %d numbers (%d distinct), expected 400"
                     % (len(H400_NGC), len(set(H400_NGC))))
    for n in H400_NGC:
        ref = "NGC %d" % n
        if ref not in by_id:
            fails.append("H400 %s is not in OpenNGC" % ref)
            continue
        tgt = master_of(ref)
        if tgt is None:
            fails.append("H400 %s is NonEx or unresolvable in OpenNGC" % ref)
            continue
        h400_rows.add(tgt)
        if tgt != ref:
            h400_via.append("%s -> %s" % (ref, tgt))

    # Rows.
    rows, types, no_coord = [], {}, []
    n_null = {"mag": 0, "maj": 0, "min": 0, "pa": 0, "sb": 0, "name": 0}
    for i in sorted(keep, key=id_sort_key):
        if i in extra:
            t, ra, dec, maj, con, name = extra[i]
            row = [i, messier_of.get(i, 0), caldwell_of.get(i, 0), t, ra_norm(ra), num(dec, 4), None,
                   num(maj, 2), None, None, con, name, 1 if i in h400_rows else 0, None]
        else:
            d = by_id[i]
            if not d["RA"].strip() or not d["Dec"].strip():
                no_coord.append(i)
                continue
            vmag, bmag = fnum(d["V-Mag"]), fnum(d["B-Mag"])
            names = [s.strip() for s in d["Common names"].split(",") if s.strip()]
            con = d["Const"].strip()
            con = {"Se1": "Ser", "Se2": "Ser"}.get(con, con)
            row = [
                i,
                messier_of.get(i, 0),
                caldwell_of.get(i, 0),
                d["Type"].strip(),
                ra_norm(hms_to_deg(d["RA"])),
                num(dms_to_deg(d["Dec"]), 4),
                num(vmag if vmag is not None else bmag, 2),
                num(fnum(d["MajAx"]), 2),
                num(fnum(d["MinAx"]), 2),
                num(fnum(d["PosAng"]), 0),
                con,
                names[0] if names else "",
                1 if i in h400_rows else 0,
                num(fnum(d["SurfBr"]), 2),
            ]
        rows.append(row)
        types[row[3]] = types.get(row[3], 0) + 1
        for k, col in (("mag", 6), ("maj", 7), ("min", 8), ("pa", 9), ("sb", 13)):
            n_null[k] += row[col] is None
        n_null["name"] += row[11] == ""
    if no_coord:
        rep.append("  WARN rows without coordinates skipped: %s" % ", ".join(no_coord))
        for i in no_coord:
            if i in messier_of or i in caldwell_of or i in h400_rows:
                fails.append("listed object %s has no coordinates" % i)

    rep.append("  rows: %d" % len(rows))
    rep.append("  per type: " + ", ".join("%s %d" % kv for kv in sorted(types.items(), key=lambda kv: -kv[1])))
    rep.append("  null: " + ", ".join("%s %d" % kv for kv in n_null.items() if kv[0] != "name")
               + "; no common name: %d" % n_null["name"])
    by_row = {r[0]: r for r in rows}

    # Messier report.
    m_rows = {r[1]: r for r in rows if r[1]}
    missing_m = [m for m in range(1, 111) if m not in m_rows]
    rep.append("  Messier: %d/110 present%s" % (110 - len(missing_m),
               "" if not missing_m else "; MISSING " + ", ".join("M%d" % m for m in missing_m)))
    if missing_m:
        fails.append("Messier objects missing: %s" % missing_m)
    special = []
    for m in (24, 25, 40, 45, 73, 102):
        r = m_rows.get(m)
        if r:
            special.append("M%d = %s (%s%s)" % (m, r[0], r[3], ", " + r[11] if r[11] else ""))
    rep.append("  Messier special cases: " + "; ".join(special))
    for n in notes:
        rep.append("  " + n)
    rep.append("  M102: OpenNGC lists M102 only as a Dup of M101 (NED); using NGC 5866 (SEDS/AL convention)")

    # Caldwell report.
    c_rows = {r[2]: r for r in rows if r[2]}
    missing_c = [c for c in range(1, 110) if c not in c_rows]
    rep.append("  Caldwell: %d/109 present%s" % (109 - len(missing_c),
               "" if not missing_c else "; MISSING " + ", ".join("C%d" % c for c in missing_c)))
    if missing_c:
        fails.append("Caldwell objects missing: %s" % missing_c)
    rep.append("  Caldwell via OpenNGC Dup rows: " + ("; ".join(via) or "none"))
    rep.append("  Caldwell rows that are not NGC/IC: " + "; ".join(
        "C%d = %s %s (%s, %.4f %+.4f)" % (r[2], r[0], r[11], r[3], r[4], r[5])
        for c, r in sorted(c_rows.items()) if not r[0].startswith(("NGC ", "IC "))))
    # Independent check: OpenNGC's own Identifiers column carries "C 0nn" for most Caldwell objects.
    o_cald = {}
    for i in order:
        for m in re.finditer(r"(?:^|,)\s*C (\d{3})\s*(?=,|$)", by_id[i]["Identifiers"]):
            o_cald.setdefault(int(m.group(1)), set()).add(master_of(i) or i)
    agree = [c for c in o_cald if c in c_rows and c_rows[c][0] in o_cald[c]]
    rep.append("  Caldwell vs OpenNGC 'Identifiers' (C nnn): %d listed there, %d agree%s" % (
        len(o_cald), len(agree), "".join(
            "; C%d: OpenNGC says %s, we use %s (published list)" % (c, "/".join(sorted(o_cald[c])),
                                                                     c_rows[c][0] if c in c_rows else "-")
            for c in sorted(o_cald) if c not in agree)))
    def tag(r):
        return " (%s)" % "/".join(([("M%d" % r[1])] if r[1] else []) + ([("C%d" % r[2])] if r[2] else [])
                                  + (["H400"] if r[12] else []))
    listed = [r for r in rows if r[1] or r[2]]
    rep.append("  Messier/Caldwell rows without a magnitude in OpenNGC: " + ", ".join(
        r[0] + tag(r) for r in listed if r[6] is None))
    odd = []
    for r in rows:
        if not (r[1] or r[2] or r[12]) or r[0] in extra:
            continue
        v, b = fnum(by_id[r[0]]["V-Mag"]), fnum(by_id[r[0]]["B-Mag"])
        if (v is not None and b is not None and abs(v - b) > 1.5) or ((r[1] or r[2]) and (r[6] or 0) > 12.5):
            odd.append("%s%s V=%s B=%s" % (r[0], tag(r), v, b))
    rep.append("  doubtful OpenNGC magnitudes on listed objects (|V-B| > 1.5, or M/C fainter than 12.5;"
               " kept as is, mag = V else B): " + ", ".join(odd))

    # Herschel 400 report.
    n_h = sum(1 for r in rows if r[12])
    rep.append("  Herschel 400: %d NGC numbers, all in OpenNGC: %s; flagged rows: %d"
               % (len(H400_NGC), "yes" if not any("H400" in f for f in fails) else "NO", n_h))
    rep.append("  H400 numbers that are OpenNGC Dup rows (flag moved to the master): " + "; ".join(h400_via))
    multi = {}
    for n in H400_NGC:
        t = master_of("NGC %d" % n)
        multi.setdefault(t, []).append(n)
    rep.append("  H400 entries sharing one OpenNGC object: " + "; ".join(
        "%s <- %s" % (t, "/".join(map(str, v))) for t, v in multi.items() if len(v) > 1))
    if n_h != len(multi):
        fails.append("H400 flagged rows %d != resolved objects %d" % (n_h, len(multi)))

    # Aliases: dropped Dup rows -> kept row, plus a few cross-identifications.
    alias = {}
    overridden = {"M %d" % m for m in MESSIER_OVERRIDE}
    for i in order:
        if by_id[i]["Type"].strip() == "Dup" and i not in overridden:
            tgt = master_of(i)
            if tgt and tgt in by_row:
                alias[i] = tgt
    for a, tgt in EXTRA_ALIASES.items():
        if tgt in by_row and a not in by_row:
            alias[a] = tgt
    alias = dict(sorted(alias.items(), key=lambda kv: id_sort_key(kv[0])))

    fields = ["id", "m", "c", "type", "ra", "dec", "mag", "maj", "min", "pa", "con", "name", "h400", "sb"]
    src = "OpenNGC " + OPENNGC_VERSION
    return ({"v": 1, "src": src, "fields": fields, "rows": rows},
            {"v": 1, "src": src, "alias": alias},
            by_row, m_rows)


# ------------------------------------------------------------------------------------------------
# Constellations (d3-celestial)
# ------------------------------------------------------------------------------------------------


def build_lines(lines_path, names_path, rep):
    with open(lines_path, encoding="utf-8") as f:
        geo_lines = json.load(f)
    with open(names_path, encoding="utf-8") as f:
        geo_names = json.load(f)
    lines, by_con = [], {}
    for feat in geo_lines["features"]:
        con = feat["id"]
        polys = [[[ra_norm(lon), num(lat, 4)] for lon, lat in poly]
                 for poly in feat["geometry"]["coordinates"]]
        if con in by_con:                 # Serpens Caput and Cauda come as two features
            by_con[con]["pts"].extend(polys)
        else:
            by_con[con] = {"con": con, "pts": polys}
            lines.append(by_con[con])
    labels = []
    for feat in geo_names["features"]:
        lon, lat = feat["geometry"]["coordinates"]
        name = feat["properties"]["name"]
        labels.append({"con": feat["id"], "name": CON_NAME_FIX.get(name, name),
                       "ra": ra_norm(lon), "dec": num(lat, 4)})
    n_poly = sum(len(c["pts"]) for c in lines)
    n_pts = sum(len(p) for c in lines for p in c["pts"])
    rep.append("  constellations with lines: %d; polylines %d; points %d; labels %d"
               % (len(lines), n_poly, n_pts, len(labels)))
    return {"v": 1, "lines": lines, "labels": labels}


# ------------------------------------------------------------------------------------------------
# Main
# ------------------------------------------------------------------------------------------------


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--out", default=os.path.normpath(os.path.join(here, "..", "catalog")),
                    help="output folder (default: %(default)s)")
    ap.add_argument("--cache", default=os.path.join(
        os.environ.get("XDG_CACHE_HOME") or os.path.expanduser("~/.cache"), "rockerstep-catalog"),
        help="download cache folder (default: %(default)s)")
    ap.add_argument("--offline", action="store_true", help="use cached downloads only")
    ap.add_argument("--no-verify", action="store_true",
                    help="accept sources whose SHA-256 differs from the pinned hash (when bumping versions)")
    args = ap.parse_args()

    rep, fails, warns = [], [], []
    rep.append("Rockerstep catalogue build, Python %s" % sys.version.split()[0])
    rep.append("== Sources")
    rep.append("  OpenNGC %s (mattiaverga/OpenNGC@%s), HYG %s (astronexus/HYG-Database@%s),"
               % (OPENNGC_VERSION, OPENNGC_COMMIT[:12], HYG_VERSION, HYG_COMMIT[:12]))
    rep.append("  d3-celestial (ofrohn/d3-celestial@%s)" % D3_COMMIT[:12])
    paths = {k: fetch(k, args.cache, args.offline, not args.no_verify, rep) for k in SOURCES}

    rep.append("== stars.json")
    stars = build_stars(paths["hyg"], rep, fails)
    rep.append("== dso.json")
    dso, alias, by_row, m_rows = build_dso([paths["ngc"], paths["addendum"]], rep, fails)
    rep.append("== dso_alias.json")
    rep.append("  aliases: %d (dropped OpenNGC Dup rows -> kept row, plus %s)"
               % (len(alias["alias"]), ", ".join("%s -> %s" % kv for kv in EXTRA_ALIASES.items())))
    rep.append("  e.g. " + ", ".join("%s -> %s" % (a, alias["alias"][a])
                                    for a in ("NGC 2244", "NGC 3190", "NGC 6885", "NGC 2372", "NGC 651")
                                    if a in alias["alias"]))
    rep.append("== lines.json")
    lines = build_lines(paths["con_lines"], paths["con_names"], rep)

    # Cross-checks.
    rep.append("== Cross-checks")
    srows = stars["rows"]
    # Constellation line vertices should be catalogue stars.
    grid = {}
    for r in srows:
        grid.setdefault((int(r[1] + 90) // 2), []).append(r)
    unmatched = 0
    n_pts = 0
    for c in lines["lines"]:
        for poly in c["pts"]:
            for ra, dec in poly:
                n_pts += 1
                cand = [r for b in (int(dec + 90) // 2 - 1, int(dec + 90) // 2, int(dec + 90) // 2 + 1)
                        for r in grid.get(b, [])]
                if not any(sep_deg(ra, dec, r[0], r[1]) < 0.05 for r in cand):
                    unmatched += 1
    rep.append("  line vertices on a stars.json star (< 0.05 deg): %d/%d" % (n_pts - unmatched, n_pts))
    # Messier positions vs SEDS.
    with open(paths["messier_check"], encoding="utf-8") as f:
        seds = {int(ft["id"][1:]): ft for ft in json.load(f)["features"]}
    seps = []
    for m in range(1, 111):
        r, s = m_rows.get(m), seds.get(m)
        if r and s:
            lon, lat = s["geometry"]["coordinates"]
            seps.append((sep_deg(r[4], r[5], lon % 360.0, lat), m, r[0], s["properties"].get("desig", "")))
    seps.sort(reverse=True)
    rep.append("  Messier vs SEDS positions: %d compared, median %.3f deg, max %.3f deg (M%d)"
               % (len(seps), statistics.median(x[0] for x in seps), seps[0][0], seps[0][1]))
    rep.append("  Messier > 0.05 deg from SEDS: " + ", ".join(
        "M%d %.3f" % (m, sp) for sp, m, _, _ in seps if sp > 0.05))
    for sp, m, i, desig in seps:
        if sp > 0.5:
            fails.append("M%d (%s) is %.2f deg from the SEDS position" % (m, i, sp))
        if desig.startswith(("NGC", "IC")) and desig.replace(" ", "") != i.replace(" ", ""):
            rep.append("  note: M%d is %s here, SEDS says %s" % (m, i, desig))

    # Spot checks.
    rep.append("== Spot checks (tolerance %.2f deg)" % SPOT_TOL_DEG)
    for label, ra, dec in SPOT_DSO:
        r = m_rows.get(int(label[1:]))
        sp = sep_deg(ra, dec, r[4], r[5])
        ok = sp <= SPOT_TOL_DEG
        rep.append("  %-4s %-7s %9.4f %+8.4f  expected %9.4f %+8.4f  sep %.4f  %s"
                   % ("OK" if ok else "WARN", label, r[4], r[5], ra, dec, sp, r[0]))
        if not ok:
            warns.append("%s is %.3f deg from the expected position" % (label, sp))
    for label, ra, dec, mag in SPOT_STARS:
        r = next((r for r in srows if r[6] == label), None)
        if r is None:
            fails.append("%s not found by name" % label)
            continue
        sp = sep_deg(ra, dec, r[0], r[1])
        ok = sp <= SPOT_TOL_DEG and abs(r[4] - mag) <= 0.05
        rep.append("  %-4s %-7s %9.4f %+8.4f  expected %9.4f %+8.4f  sep %.4f  mag %.2f (expected ~%.2f)"
                   % ("OK" if ok else "FAIL", label, r[0], r[1], ra, dec, sp, r[4], mag))
        if not ok:
            fails.append("%s position/magnitude off" % label)
    btl = next((r for r in srows if r[6] == "Betelgeuse"), None)
    rep.append("  %-4s Betelgeuse named: %s" % ("OK" if btl else "FAIL", btl and "%s, V %.2f" % (btl[7], btl[4])))
    if not btl:
        fails.append("Betelgeuse not named")
    first = srows[0]
    ok = first[6] == "Sirius"
    rep.append("  %-4s brightest star: %s %s V %.2f" % ("OK" if ok else "FAIL", first[6], first[7], first[4]))
    if not ok:
        fails.append("brightest star is not Sirius")

    # Write.
    os.makedirs(args.out, exist_ok=True)
    rep.append("== Files (%s)" % args.out)
    total_raw = total_gz = 0
    for fname, obj in (("stars.json", stars), ("dso.json", dso), ("lines.json", lines),
                       ("dso_alias.json", alias)):
        data = (dumps(obj) + "\n").encode("utf-8")
        json.loads(data)
        tmp = os.path.join(args.out, fname + ".tmp")
        with open(tmp, "wb") as f:
            f.write(data)
        os.replace(tmp, os.path.join(args.out, fname))
        gz = len(gzip.compress(data, compresslevel=9, mtime=0))
        total_raw += len(data)
        total_gz += gz
        rep.append("  %-15s %9d bytes raw %8d bytes gzip -9" % (fname, len(data), gz))
    rep.append("  %-15s %9d bytes raw %8d bytes gzip -9" % ("total", total_raw, total_gz))

    rep.append("== Result")
    for w in warns:
        rep.append("  WARN " + w)
    for f in fails:
        rep.append("  FAIL " + f)
    rep.append("  %s (%d hard failures, %d warnings)" % ("FAILED" if fails else "OK", len(fails), len(warns)))
    print("\n".join(rep))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
