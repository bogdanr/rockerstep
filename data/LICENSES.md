# Data licences

The firmware is GPL-3.0. The catalogue files in `data/catalog/` are derived from third-party
datasets and keep those datasets' licences. They are separate data files that the firmware stores
and serves to the web app. `data/tools/build_catalog.py` regenerates them from pinned sources (see
`data/tools/README.md`).

| File | Derived from | Licence of the file |
|---|---|---|
| `data/catalog/stars.json` | HYG Database v4.1 | CC BY-SA 4.0 |
| `data/catalog/dso.json` | OpenNGC v20260501 (+ Messier/Caldwell/Herschel 400 membership, see below) | CC BY-SA 4.0 |
| `data/catalog/dso_alias.json` | OpenNGC v20260501 | CC BY-SA 4.0 |
| `data/catalog/lines.json` | d3-celestial constellation data | BSD-3-Clause |
| `data/tools/build_catalog.py` | (Rockerstep code) | GPL-3.0-or-later |

Creative Commons lists GPLv3 as a (one-way) compatible licence for adaptations of BY-SA 4.0 material
(<https://creativecommons.org/share-your-work/licensing-considerations/compatible-licenses/>). That matters only if the data is ever compiled
into GPL code rather than shipped as separate files.

## Suggested attribution (About screen / documentation)

> Star data: HYG Database v4.1 by David Nash (astronexus.com), CC BY-SA 4.0.
> Deep-sky data: OpenNGC by Mattia Verga, CC BY-SA 4.0.
> Constellation lines and label positions: d3-celestial, © 2015 Olaf Frohn, BSD-3-Clause.
> Star names: IAU Working Group on Star Names.
> Caldwell numbers after Patrick Moore / Sky & Telescope; Herschel 400 list after the
> Astronomical League. Catalogue data modified for Rockerstep (subset, unit conversion, rounding).

## HYG Database (stars.json)

- Author: David Nash (astronexus). Source: <https://github.com/astronexus/HYG-Database>, file
  `hyg/CURRENT/hygdata_v41.csv`, commit `c7f7f883fe678cc7680169a50ccd7dcc49b060ce`.
- Licence: Creative Commons Attribution-ShareAlike 4.0 International,
  <https://creativecommons.org/licenses/by-sa/4.0/>.
- HYG compiles the Hipparcos, Yale Bright Star and Gliese catalogues. Its proper names come from
  the IAU Working Group on Star Names (IAU material is published under CC BY 4.0).
- Changes made for Rockerstep: only stars with V ≤ 6.5 (Sun removed); only the columns ra, dec, pmra,
  pmdec, mag, ci, proper, bayer/flam, hip, con. RA converted from hours to degrees. Values rounded
  (positions 4 decimals, proper motions to integers, magnitudes 2 decimals). Bayer designations
  rewritten with Greek letters. Non-IAU names removed. Rows sorted by magnitude.
- The derived `stars.json` is licensed CC BY-SA 4.0.

## OpenNGC (dso.json, dso_alias.json)

- Author: Mattia Verga. Source: <https://github.com/mattiaverga/OpenNGC>, release `v20260501`
  (commit `36cb178a0f69dba8bfc03a99c10512831edf1c6b`), files `database_files/NGC.csv` and
  `database_files/addendum.csv`.
- Licence: Creative Commons Attribution-ShareAlike 4.0 International,
  <https://creativecommons.org/licenses/by-sa/4.0/>.
- OpenNGC itself compiles data from NED, SIMBAD, HyperLeda, HEASARC tables and Harold Corwin's
  NGC/IC notes (see its README).
- Changes made for Rockerstep: duplicate (`Dup`) and non-existent (`NonEx`) rows removed. Duplicate
  designations kept as an alias map. Selected columns only, with sexagesimal coordinates
  converted to degrees and values rounded. Ids reformatted ("NGC0224" → "NGC 224"). Serpens
  Caput/Cauda merged to "Ser". Only the first common name kept. Messier, Caldwell and
  Herschel 400 membership added. M102 assigned to NGC 5866.
- The derived `dso.json` and `dso_alias.json` are licensed CC BY-SA 4.0.

### Membership lists used for the m, c and h400 columns

These are lists of object identifications (facts), credited here:

- Messier numbers: OpenNGC's M column; M102 = NGC 5866 following SEDS
  (<http://www.messier.seds.org/>) and the Astronomical League.
- Caldwell catalogue: compiled by Sir Patrick Moore, published by Sky & Telescope (December 1995).
  Identifications from the SEDS list <http://www.messier.seds.org/xtra/similar/caldwell.html>,
  checked against Wikipedia "Caldwell catalogue" (CC BY-SA 4.0) and OpenNGC's identifiers.
- Herschel 400: selected by the Ancient City Astronomy Club (St. Augustine, Florida) for the
  Astronomical League Herschel 400 Observing Program. List from
  <https://www.astroleague.org/herschel-400-observing-program/>, checked against Wikipedia
  "Herschel 400 Catalogue" (CC BY-SA 4.0).

## d3-celestial (lines.json)

- Source: <https://github.com/ofrohn/d3-celestial>, files `data/constellations.lines.json` and
  `data/constellations.json`, commit `7e720a3de062059d4c5400a379146a601d9010e0`. The data is
  based on the IAU constellation pages, with label positions and some line changes by Olaf Frohn.
- Changes made for Rockerstep: longitudes converted to RA 0–360°. Serpens line features merged.
  Only the IAU name and label position kept per constellation. "Corona Austrina" renamed
  "Corona Australis".
- `data/messier.json` from the same commit (SEDS Messier positions) is used by the build script
  only as a validation reference. It is not redistributed.
- Licence (BSD-3-Clause), reproduced as required:

```
Copyright (c) 2015, Olaf Frohn
All rights reserved.

Redistribution and use in source and binary forms, with or without modification, are permitted
provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions
   and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice, this list of
   conditions and the following disclaimer in the documentation and/or other materials provided
   with the distribution.

3. Neither the name of the copyright holder nor the names of its contributors may be used to
   endorse or promote products derived from this software without specific prior written
   permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR
IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND
FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER
IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT
OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```
