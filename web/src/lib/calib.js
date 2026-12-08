// Sky calibration: choose 12-16 bright stars spread over the whole sky (all azimuths,
// altitudes 15-80°) and order them so the telescope does not zig-zag across the sky.
import { mul3, sepVec, azAltOf, vecAzAlt, wrap360 } from './vec.js';
import { makeFrame } from './coords.js';

// Target directions: 8 around at ~28°, 4 at ~55°, 2 high.
const TARGETS = [
  ...[0, 45, 90, 135, 180, 225, 270, 315].map((az) => [az, 28]),
  ...[22, 112, 202, 292].map((az) => [az, 55]),
  [67, 74], [247, 74],
];

export function pickCalibrationStars(cat, ms, site, opts = {}) {
  const { count = 14, minAlt = 18, maxAlt = 80, magLimit = 3.2, horizonFn = () => 0, startAz = 0, exclude = new Set() } = opts;
  const f = makeFrame(ms, site.lat, site.lon);
  const s = cat.stars;
  const cands = [];
  const kept = [];
  for (let i = 0; i < s.n; i++) {
    if (s.mag[i] > magLimit) continue;
    if (exclude.has(i)) continue;
    const vj = [s.vec[i * 3], s.vec[i * 3 + 1], s.vec[i * 3 + 2]];
    if (kept.some((k) => sepVec(k, vj) < 0.5)) continue; // close pairs confuse the user
    kept.push(vj);
    const v = mul3(f.m, vj);
    const h = azAltOf(v);
    if (h.alt < Math.max(minAlt, horizonFn(h.az) + 5) || h.alt > maxAlt) continue;
    cands.push({ index: i, v, az: h.az, alt: h.alt, mag: s.mag[i], name: s.name[i] || s.desig[i] });
  }
  const chosen = [];
  const used = new Set();
  for (const [taz, talt] of TARGETS.slice(0, Math.max(count, 8))) {
    const t = vecAzAlt(taz, talt);
    let best = null, bestScore = Infinity;
    for (const c of cands) {
      if (used.has(c.index)) continue;
      const d = sepVec(t, c.v);
      if (d > 30) continue;
      // Not too close to an already chosen star.
      if (chosen.some((x) => sepVec(x.v, c.v) < 15)) continue;
      const score = d + 4 * c.mag + (c.name ? 0 : 3);
      if (score < bestScore) {
        bestScore = score;
        best = c;
      }
    }
    if (best) {
      used.add(best.index);
      chosen.push(best);
    }
  }
  // Fill up to `count` with the stars farthest from everything chosen.
  while (chosen.length < count) {
    let best = null, bestD = 12;
    for (const c of cands) {
      if (used.has(c.index)) continue;
      const d = Math.min(...chosen.map((x) => sepVec(x.v, c.v)));
      if (d > bestD) {
        bestD = d;
        best = c;
      }
    }
    if (!best) break;
    used.add(best.index);
    chosen.push(best);
  }
  return orderTour(chosen, startAz);
}

// Low stars in azimuth order, then high stars in reverse: one sweep around and back.
export function orderTour(stars, startAz = 0) {
  const key = (c) => wrap360(c.az - startAz);
  const low = stars.filter((c) => c.alt < 42).sort((a, b) => key(a) - key(b));
  const high = stars.filter((c) => c.alt >= 42).sort((a, b) => key(b) - key(a));
  return [...low, ...high];
}

// How well a set of points covers the sky: azimuth octants and altitude bands hit.
export function coverage(points) {
  const oct = new Set(), bands = new Set();
  for (const p of points) {
    oct.add(Math.floor(wrap360(p.az + 22.5) / 45) % 8);
    bands.add(p.alt < 35 ? 0 : p.alt < 60 ? 1 : 2);
  }
  return { octants: oct.size, bands: bands.size };
}
