# Sky catalogue build

`build_catalog.py` downloads the pinned upstream datasets, converts them and writes the files the
web app loads from the board:

| File | Content | Source |
|---|---|---|
| `data/catalog/stars.json` | 8,920 stars with V ≤ 6.5 (Sun excluded), brightest first | HYG v4.1 |
| `data/catalog/dso.json` | 13,371 NGC/IC/addendum objects with Messier, Caldwell and Herschel 400 flags | OpenNGC v20260501 |
| `data/catalog/dso_alias.json` | 653 designations that are not row ids → row id (see below) | OpenNGC v20260501 |
| `data/catalog/lines.json` | constellation stick figures (88) and label positions (89) | d3-celestial |

Licences and attribution: [`../LICENSES.md`](../LICENSES.md).

## Regenerate

Needs Python 3.8 or newer (standard library only), internet access and about 40 MB for the
download cache. Nothing is installed.

```sh
python3 -I data/tools/build_catalog.py            # writes data/catalog/*.json
python3 -I data/tools/build_catalog.py --help     # --out DIR, --cache DIR, --offline, --no-verify
```

The default cache is `~/.cache/rockerstep-catalog` (outside the repo). The run takes about 10 s plus
the downloads, prints the validation report on stdout and exits with status 1 if a hard check
fails. The output is deterministic: the same sources give byte-identical files.

To build on another machine (for example a build server) and copy back only the results:

```sh
HOST=user@build-host                        # any machine with Python 3 and internet
DIR=rockerstep-catalog                       # work folder there; the downloads stay there
ssh $HOST "mkdir -p $DIR/tools"
scp data/tools/build_catalog.py $HOST:$DIR/tools/
ssh $HOST "cd $DIR && python3 -I tools/build_catalog.py --cache downloads --out out | tee report.txt"
scp "$HOST:$DIR/out/*.json" data/catalog/
```

## Pinned sources

Every file is fetched from an immutable commit URL and checked against the SHA-256 in `SOURCES`.

| Dataset | Version | Commit | Files |
|---|---|---|---|
| [OpenNGC](https://github.com/mattiaverga/OpenNGC) | release v20260501 | `36cb178a0f69dba8bfc03a99c10512831edf1c6b` | `database_files/NGC.csv`, `database_files/addendum.csv` |
| [HYG Database](https://github.com/astronexus/HYG-Database) | v4.1 (`hyg/CURRENT`) | `c7f7f883fe678cc7680169a50ccd7dcc49b060ce` | `hyg/CURRENT/hygdata_v41.csv` |
| [d3-celestial](https://github.com/ofrohn/d3-celestial) | master (2022-07-05) | `7e720a3de062059d4c5400a379146a601d9010e0` | `data/constellations.lines.json`, `data/constellations.json` |
| d3-celestial (validation only) | same | same | `data/messier.json` (SEDS Messier positions; not copied into the outputs) |

The Caldwell and Herschel 400 lists are embedded in the script (`CALDWELL`, `H400_NGC`) with
comments naming their sources, so a rebuild never scrapes web pages.

To move to a newer upstream version: change the version/commit constants, run with `--no-verify`,
read the report (it prints the new hashes and flags anything that no longer resolves), then paste
the new hashes into `SOURCES`. Check `NON_IAU_NAMES` and the Messier/Caldwell notes again.

## Output formats

Minified UTF-8 JSON. All coordinates are J2000 (ICRS), in degrees, rounded to 4 decimals
(0.36″); RA is in [0, 360). Magnitudes have 2 decimals. Unknown values are `null`. Numbers with no
fractional part are written as integers (`41` instead of `41.0`).

### stars.json

```json
{"v":1,"src":"HYG v4.1","fields":["ra","dec","pmra","pmdec","mag","bv","name","desig","hip","con"],
 "rows":[[101.2872,-16.7161,-546,-1223,-1.44,0.01,"Sirius","α CMa",32349,"CMa"], ...]}
```

- Positions are for epoch J2000.0. `pmra` is μα·cos δ and `pmdec` is μδ, integer mas/yr. HYG's
  `pmra` already includes cos δ (Polaris: 44 mas/yr, as in Hipparcos; HYG's own `pmrarad` equals
  `pmra` in radians, so it is not divided by cos δ either). To propagate: Δα = pmra / cos δ · Δt.
- `mag` is V, `bv` the B−V colour index (40 stars have none).
- `name` is an IAU WGSN name or `""`. HYG's `proper` column also holds a few non-IAU entries; the
  script drops them and lists them in the report: Gould numbers ("82 G. Eri"), traditional or
  catalogue names (`NON_IAU_NAMES`: Cih, Graffias, Groombridge 1830, p Eridani, Ras Elased
  Australis) and the unofficial "<name> B" secondaries added in HYG 4.1 (Albireo B, Castor B…).
  339 stars are named.
- `desig`: Bayer letter in Greek with a superscript number (`"α UMi"`, `"ο² Eri"`), else Flamsteed
  (`"61 Cyg"`), else `""`. Components share a designation (both 61 Cyg stars are `"61 Cyg"`).
- `hip` is the Hipparcos number or 0, `con` the IAU abbreviation (Serpens is `Ser`).
- HYG lists some components of multiple stars separately. 50 rows have no HIP number; most are
  Gliese "B" components a few arcseconds from a brighter star. One of them is an anonymous V 0.96
  row 13″ from Capella (Gl 194B). The report counts star pairs closer than 30″ (61). The
  two-star identification and the chart should merge stars closer than about 1′.

### dso.json

```json
{"v":1,"src":"OpenNGC v20260501","fields":["id","m","c","type","ra","dec","mag","maj","min","pa","con","name","h400","sb"],
 "rows":[["NGC 224",31,0,"G",10.6848,41.2691,3.44,177.83,69.66,35,"And","Andromeda Galaxy",0,23.63], ...]}
```

- `id`: `NGC0224` → `"NGC 224"`, `IC0434` → `"IC 434"`, suffixes kept (`"NGC 5194A"`,
  `"IC 80 NED01"`); addendum rows keep their own id with the number unpadded (`Mel022` →
  `"Mel 22"`, `ESO056-115` → `"ESO 56-115"`, `M040` → `"M 40"`, `C009` → `"C 9"`). Rows are
  sorted NGC, IC, then the addendum catalogues.
- `m` Messier number or 0, `c` Caldwell number or 0, `h400` 1/0.
- `type`: OpenNGC code as is (G, GPair, GTrpl, GGroup, GCl, OCl, Cl+N, \*Ass, PN, HII, EmN, RfN,
  Neb, SNR, DrkN, Nova, \*, \*\*, Other). `Dup` and `NonEx` rows are dropped.
- `mag`: OpenNGC V-Mag, else B-Mag, else `null`. `maj`/`min` in arcmin, `pa` in degrees (north
  through east), `sb` = OpenNGC SurfBr (mean B surface brightness within the 25 mag/arcsec²
  isophote, galaxies only). `con` is the IAU abbreviation (OpenNGC's `Se1`/`Se2` become `Ser`).
  `name` is the first OpenNGC common name or `""`.

### dso_alias.json

```json
{"v":1,"src":"OpenNGC v20260501","alias":{"NGC 2244":"NGC 2239","NGC 3190":"NGC 3189", ...}}
```

Dropping OpenNGC's `Dup` rows removes some well-known designations, because OpenNGC keeps the
other number of the pair. For example, the Rosette cluster NGC 2244 (C50, H400) is a Dup of
NGC 2239. This map sends every dropped Dup designation (651 rows; the M102 row is left out, see
below) plus `Sh2-155` → `C 9` and `Mel 25` → `C 41` to the row id, so search can still find
them. It is optional: the other files do not depend on it.

### lines.json

```json
{"v":1,"lines":[{"con":"And","pts":[[[30.9748,42.3297],[17.433,35.6206], ...], ...]}, ...],
 "labels":[{"con":"And","name":"Andromeda","ra":0.75,"dec":43}, ...]}
```

- d3-celestial longitudes (−180…180) are converted to RA 0…360. A segment can cross RA 0/360
  (for example in Pegasus), so draw it on the sphere (unit vectors / projected points), not by
  interpolating RA linearly.
- Serpens Caput and Cauda come as two d3 features; their polylines are merged into one `Ser`
  entry. The labels keep both (`"Serpens Caput"`, `"Serpens Cauda"`), so there are 89 labels.
  d3's "Corona Austrina" is renamed to the IAU name "Corona Australis".
- All 893 line vertices are stars in `stars.json` (checked within 0.05°).

## Lists and judgement calls

- **Messier**: from OpenNGC's M column. M40 = addendum `M 40` (Winnecke 4), M45 = `Mel 22`,
  M24 = IC 4715 (Small Sagittarius Star Cloud), M25 = IC 4725, M73 = NGC 6994 (asterism, type
  `Other`). **M102 = NGC 5866** (Spindle Galaxy). OpenNGC, following NED, has M102 only as a
  duplicate of M101. We use the identification of SEDS, the Astronomical League Messier list and
  most planetarium programs, so M102 points to an object you can actually observe separately. The
  script asserts that no Dup row carries a Messier number that would be lost.
- **Caldwell**: SEDS list checked entry by entry against Wikipedia and against the `C nnn`
  identifiers in OpenNGC's own Identifiers column (104 of 105 agree).
  - C89 = NGC 6087, the S Normae Cluster. The original list printed "NGC 6067", a known typo.
  - C33 = NGC 6992 (listed as "6992/5"), C49 = NGC 2237 (listed as "2237-9"). OpenNGC tags the
    Rosette's NGC 2238 row as C49 instead; we follow the published list.
  - C9 (Cave Nebula, Sh2-155), C14 (Double Cluster), C41 (Hyades, Mel 25) and C99 (Coalsack) are
    the OpenNGC addendum rows `C 9`, `C 14`, `C 41`, `C 99`. NGC 869 and NGC 884 also stay
    separate rows. If a future OpenNGC lacks one of these rows, the script adds it from
    `CALDWELL_FALLBACK`.
  - C37 (NGC 6885) and C50 (NGC 2244) are OpenNGC Dup rows. Their Caldwell numbers move to the
    rows they duplicate, NGC 6882 and NGC 2239.
- **Herschel 400**: the Astronomical League's list in NGC order (400 numbers). It was
  cross-checked against the League's constellation- and chart-ordered lists and against
  Wikipedia. The League notes that its printed manual has NGC 1750 where the web list has
  NGC 7814 and accepts either; we use the web list. All 400 numbers exist in OpenNGC. Nine are Dup
  rows, so their flag moves to the row they duplicate. Two list pairs are one OpenNGC object each
  (NGC 2371/2372 and NGC 6882/6885), so 398 rows have `h400 = 1`.
- **Positions**: OpenNGC's centre for M45 (`Mel 22`) is essentially Alcyone, 0.11° from the SEDS
  centre. For the Coalsack, OpenNGC uses SIMBAD (12h31m −63.7°, l = 300.7°, b = −1.0°); other
  sources give about 12h50m −62.5°. Both are inside the 7° cloud. Messier positions agree with
  SEDS to a median of 0.009°; the largest differences (up to 0.32°, M44) are centres of large open
  clusters.
- **Magnitudes**: OpenNGC has no magnitude for some clusters (C49, C68, C82, C94, C102 and the
  four Caldwell addendum rows). A few of its V values look wrong: NGC 253 has V 11.11 against
  B 7.94, NGC 4945 has V 11.86, and NGC 6882 (C37) has V 14.1. They are kept as is (the rule is
  V, else B, with no hand edits). The report lists every Messier/Caldwell/H400 object whose V and
  B differ by more than 1.5 mag. Swapping to B would be wrong for others, such as M15, where B is
  the bad value (3.0).
