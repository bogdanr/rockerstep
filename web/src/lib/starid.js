// Star identification for the "two bright stars, no names needed" alignment (docs/api.md section 6).
//
// The user centres any bright star and the app calls align.capture; then a second one (and a third
// if needed). Each capture gives the mount angles (mAz, mAlt) and the time. The mount's azimuth zero
// is unknown and its base may be slightly tilted, but the ANGLE between two pointings is the same in
// the mount frame and on the sky. We compare that angle with the angles between pairs of bright
// stars/planets (at their own capture times), check the altitudes (base roughly level) and the
// handedness, and rank the pairs.
//
// Two scoring models:
//  - 'spec': exactly docs/api.md section 6 (score = angle mismatch + 0.1 x altitude mismatch).
//  - 'fit' (default): the same filters, but each candidate pair also gets its own estimate of the
//    altitude-zero error e (the bubble-level zero is never perfect, and a common altitude error
//    changes the angle between two pointings by up to ~1.2 e) and of the base tilt (rotation fitted
//    to the pair). Score = (angle mismatch / 0.3°)² + (e / 0.7°)² + (tilt / 1.5°)², i.e. how
//    plausible the pair is for a telescope that is roughly level with a roughly set altitude zero.
//    In simulation this identifies far more pairs automatically and almost never confidently wrong
//    (tests/web/starid.test.mjs prints the rates).
import { D2R, R2D, cross, len, dot, normalize, sepVec, vecAzAlt, azAltOf, mul3 } from './vec.js';
import { makeFrame, refraction } from './coords.js';
import { bodyRaDec, bodyInfo } from './sky.js';

export const DEFAULTS = {
  model: 'fit',
  magLimit: 2.5, // stars
  planetMag: 1.5, // planets
  angleTol: 0.6, // degrees: pair angle mismatch for a confident answer
  softAngleTol: 1.0, // degrees: also listed (noisy captures), but never "confident"
  altTol: 8, // degrees: |alt(candidate) - mAlt|
  mergeArcmin: 1, // catalogue rows closer than this are one star
  // 'spec' model
  altWeight: 0.1,
  margin: 0.3, // degrees
  // 'fit' model
  sigmaAngle: 0.3, // degrees
  sigmaAltZero: 0.7, // degrees
  sigmaTilt: 1.5, // degrees
  altZeroMax: 2.5, // degrees
  magPrior: 0.5, // score per magnitude: people pick bright stars
  marginFit: 4, // score units (likelihood ratio ~7)
  fitGate: 9, // a confident answer also needs a plausible fit of the best pair (score without the magnitude prior)
};

// Bright candidates with their apparent horizontal vectors at each capture time.
export function buildCandidates(cat, captures, site, opts = {}) {
  const o = { ...DEFAULTS, ...opts };
  const s = cat.stars;
  const frames = captures.map((c) => makeFrame(c.t, site.lat, site.lon));
  const out = [];
  const kept = [];
  for (let i = 0; i < s.n; i++) {
    if (s.mag[i] > o.magLimit) continue;
    const vj = [s.vec[i * 3], s.vec[i * 3 + 1], s.vec[i * 3 + 2]];
    // Merge companion rows (< 1') into the brighter star (rows are sorted brightest first).
    if (kept.some((k) => sepVec(k, vj) < o.mergeArcmin / 60)) continue;
    kept.push(vj);
    out.push(candidateFrom({
      kind: 'star', index: i, name: s.name[i] || s.desig[i] || `HIP ${s.hip[i]}`, desig: s.desig[i],
      ra: s.ra[i], dec: s.dec[i], pmra: s.pmra[i], pmdec: s.pmdec[i], mag: s.mag[i], hip: s.hip[i],
    }, frames.map((f) => mul3(f.m, vj))));
  }
  if (o.planetMag != null) {
    for (const body of ['Mercury', 'Venus', 'Mars', 'Jupiter', 'Saturn']) {
      const info = bodyInfo(body, captures[0].t, site, frames[0]);
      if (info.mag == null || info.mag > o.planetMag) continue;
      const pos = captures.map((c) => bodyRaDec(body, c.t, site));
      out.push(candidateFrom({
        kind: 'planet', body, name: body, mag: info.mag,
        // J2000 position at each capture time (planets move): used for align.add.
        raAt: pos.map((p) => p.ra), decAt: pos.map((p) => p.dec), ra: pos[0].ra, dec: pos[0].dec,
      }, frames.map((f, k) => {
        const a = D2R * pos[k].ra, d = D2R * pos[k].dec;
        return mul3(f.m, [Math.cos(d) * Math.cos(a), Math.cos(d) * Math.sin(a), Math.sin(d)]);
      })));
    }
  }
  return out;
}

function candidateFrom(c, geoVecs) {
  // Apparent (refracted) direction: what the tube points at.
  c.alts = [];
  c.azs = [];
  c.vecs = geoVecs.map((v) => {
    const h = azAltOf(v);
    const alt = h.alt + refraction(h.alt);
    c.alts.push(alt);
    c.azs.push(h.az);
    return vecAzAlt(h.az, alt);
  });
  return c;
}

const mountVec = (c, e = 0) => vecAzAlt(c.mAz, c.mAlt - e);

// Sign of the "turn" from a to b seen from above: +1, -1, or 0 when too close to call.
function handed(a, b) {
  const c = cross(a, b);
  const l = len(c);
  if (l < 1e-6) return 0;
  const z = c[2] / l;
  if (Math.abs(z) < Math.sin(5 * D2R)) return 0;
  return z > 0 ? 1 : -1;
}

// Tilt (degrees) of the rotation that takes sky vectors (s1, s2) onto mount vectors (m1, m2),
// fitted symmetrically (bisector + normal), i.e. the angle between the mount's and the true zenith.
function pairTilt(s1, s2, m1, m2) {
  const su = normalize([s1[0] + s2[0], s1[1] + s2[1], s1[2] + s2[2]]);
  const sw = normalize(cross(s1, s2));
  const sv = cross(sw, su);
  const mu = normalize([m1[0] + m2[0], m1[1] + m2[1], m1[2] + m2[2]]);
  const mw = normalize(cross(m1, m2));
  const mv = cross(mw, mu);
  // R = M S^T ; (R z) . z = sum_k M_z,k (S_k . z)
  const zz = mu[2] * su[2] + mv[2] * sv[2] + mw[2] * sw[2];
  return Math.acos(Math.max(-1, Math.min(1, zz))) * R2D;
}

// Best altitude-zero error e for a pair (1-D search) under the 'fit' model.
function fitPair(ci, cj, sA, sB, sAngle, o) {
  let best = null;
  const evalAt = (e) => {
    const n1 = mountVec(ci, e), n2 = mountVec(cj, e);
    const ang = sepVec(n1, n2) - sAngle;
    const tilt = pairTilt(sA, sB, n1, n2);
    const J = (ang / o.sigmaAngle) ** 2 + (e / o.sigmaAltZero) ** 2 + (tilt / o.sigmaTilt) ** 2;
    const r = { e, angErr: Math.abs(ang), tilt, J };
    if (!best || J < best.J) best = r;
    return J;
  };
  const step = 0.5;
  for (let e = -o.altZeroMax; e <= o.altZeroMax + 1e-9; e += step) evalAt(e);
  // Parabolic refinement around the best grid point.
  const e0 = best.e;
  const j0 = best.J, jm = evalAt(e0 - step / 2), jp = evalAt(e0 + step / 2);
  const den = jm - 2 * j0 + jp;
  if (den > 1e-9) {
    const e1 = e0 + ((step / 2) * (jm - jp)) / (2 * den);
    if (Math.abs(e1) <= o.altZeroMax) evalAt(e1);
  }
  return best;
}

// Score every ordered pair of candidates for captures (i, j).
function scorePairs(cands, ci, cj, i, j, o, tol) {
  const m1 = mountVec(ci), m2 = mountVec(cj);
  const mAngle = sepVec(m1, m2);
  const mHand = handed(m1, m2);
  const fit = o.model !== 'spec';
  const pre = tol + (fit ? 1.6 * o.altZeroMax : 0);
  const out = [];
  for (const A of cands) {
    const altA = A.alts[i];
    if (altA < -1) continue;
    const dA = ci.mAlt - altA;
    if (Math.abs(dA) > o.altTol) continue;
    for (const B of cands) {
      if (B === A) continue;
      const altB = B.alts[j];
      if (altB < -1) continue;
      const dB = cj.mAlt - altB;
      if (Math.abs(dB) > o.altTol) continue;
      const sA = A.vecs[i], sB = B.vecs[j];
      const sAngle = sepVec(sA, sB);
      if (Math.abs(sAngle - mAngle) > pre) continue;
      const sHand = handed(sA, sB);
      if (mHand && sHand && mHand !== sHand) continue;
      if (!fit) {
        const angErr = Math.abs(sAngle - mAngle);
        const altErr = (Math.abs(dA) + Math.abs(dB)) / 2;
        out.push({ a: A, b: B, e: 0, tilt: null, angErr, altErr, score: angErr + o.altWeight * altErr });
        continue;
      }
      const f = fitPair(ci, cj, sA, sB, sAngle, o);
      if (f.angErr > tol) continue;
      const prior = o.magPrior * (Math.max(A.mag, -1.5) + Math.max(B.mag, -1.5));
      out.push({ a: A, b: B, e: f.e, tilt: f.tilt, angErr: f.angErr, altErr: (Math.abs(dA - f.e) + Math.abs(dB - f.e)) / 2, fitJ: f.J, score: f.J + prior });
    }
  }
  return out;
}

function decide(ranked, o) {
  const best = ranked[0];
  if (!best || best.angErr > o.angleTol) return false;
  if (o.model !== 'spec' && best.fitJ != null && best.fitJ > o.fitGate) return false;
  if (ranked.length === 1) return true;
  return ranked[1].score - best.score > (o.model === 'spec' ? o.margin : o.marginFit);
}

// Identify two captures. Returns {confident, ranked:[{stars:[A,B], score, angErr, altErr, e, tilt}], sepDeg}.
export function identifyPair(captures, cands, opts = {}) {
  const o = { ...DEFAULTS, ...opts };
  const [c1, c2] = captures;
  const pairs = scorePairs(cands, c1, c2, 0, 1, o, o.softAngleTol).sort((x, y) => x.score - y.score);
  const ranked = pairs.slice(0, 6).map((p) => ({ stars: [p.a, p.b], score: p.score, fitJ: p.fitJ, angErr: p.angErr, altErr: p.altErr, e: p.e, tilt: p.tilt }));
  return { confident: decide(ranked, o), ranked, sepDeg: sepVec(mountVec(c1), mountVec(c2)) };
}

// Identify three captures (after an ambiguous pair, or to check). Scores the whole triangle.
export function identifyTriple(captures, cands, opts = {}) {
  const o = { ...DEFAULTS, ...opts };
  const [c1, c2, c3] = captures;
  const tol = o.softAngleTol;
  const fit = o.model !== 'spec';
  const p12 = scorePairs(cands, c1, c2, 0, 1, o, tol);
  const m1 = mountVec(c1), m3 = mountVec(c3);
  const hm13 = handed(m1, m3);
  const triples = [];
  for (const p of p12) {
    const sA = p.a.vecs[0], sB = p.b.vecs[1];
    const sAB = sepVec(sA, sB);
    const e0 = p.e || 0;
    const q1 = mountVec(c1, e0), q2 = mountVec(c2, e0), q3 = mountVec(c3, e0);
    const q13 = sepVec(q1, q3), q23 = sepVec(q2, q3);
    for (const C of cands) {
      if (C === p.a || C === p.b) continue;
      const altC = C.alts[2];
      if (altC < -1) continue;
      const dC = c3.mAlt - altC;
      if (Math.abs(dC) > o.altTol) continue;
      const sC = C.vecs[2];
      const sAC = sepVec(sA, sC), sBC = sepVec(sB, sC);
      // Quick reject at the pair's own altitude-zero estimate.
      if (Math.abs(sAC - q13) > tol + 1 || Math.abs(sBC - q23) > tol + 1) continue;
      const hs = handed(sA, sC);
      if (hm13 && hs && hm13 !== hs) continue;
      let best = null;
      const evalAt = (e) => {
        const n1 = mountVec(c1, e), n2 = mountVec(c2, e), n3 = mountVec(c3, e);
        const r12 = sepVec(n1, n2) - sAB, r13 = sepVec(n1, n3) - sAC, r23 = sepVec(n2, n3) - sBC;
        const tilt = pairTilt(sA, sB, n1, n2);
        const J = (r12 * r12 + r13 * r13 + r23 * r23) / (o.sigmaAngle * o.sigmaAngle) + (e / o.sigmaAltZero) ** 2 + (tilt / o.sigmaTilt) ** 2;
        const maxR = Math.max(Math.abs(r12), Math.abs(r13), Math.abs(r23));
        const rms = Math.sqrt((r12 * r12 + r13 * r13 + r23 * r23) / 3);
        if (!best || J < best.J) best = { e, J, maxR, rms, tilt };
        return J;
      };
      if (fit) {
        for (let e = -o.altZeroMax; e <= o.altZeroMax + 1e-9; e += 0.5) evalAt(e);
        const eb = best.e, jb = best.J, jm = evalAt(eb - 0.25), jp = evalAt(eb + 0.25);
        const den = jm - 2 * jb + jp;
        if (den > 1e-9) {
          const e1 = eb + (0.25 * (jm - jp)) / (2 * den);
          if (Math.abs(e1) <= o.altZeroMax) evalAt(e1);
        }
      } else evalAt(0);
      if (best.maxR > tol) continue;
      const altErr = (Math.abs(c1.mAlt - p.a.alts[0] - best.e) + Math.abs(c2.mAlt - p.b.alts[1] - best.e) + Math.abs(dC - best.e)) / 3;
      const score = fit
        ? best.J + o.magPrior * (Math.max(p.a.mag, -1.5) + Math.max(p.b.mag, -1.5) + Math.max(C.mag, -1.5))
        : best.rms + o.altWeight * altErr;
      triples.push({ stars: [p.a, p.b, C], angErr: best.rms, altErr, e: best.e, tilt: best.tilt, fitJ: fit ? best.J : null, score });
    }
  }
  triples.sort((x, y) => x.score - y.score);
  const ranked = triples.slice(0, 6);
  return { confident: decide(ranked, o), ranked };
}

// Convenience: build candidates and identify 2 or 3 captures; retries with fainter stars when
// nothing matches (the user may have picked a mag 2.5-3 star).
export function identify(cat, captures, site, opts = {}) {
  let cands = buildCandidates(cat, captures, site, opts);
  const run = (c) => (captures.length >= 3 ? identifyTriple(captures.slice(0, 3), c, opts) : identifyPair(captures, c, opts));
  let res = run(cands);
  if (!res.ranked.length && (opts.magLimit ?? DEFAULTS.magLimit) < 3) {
    cands = buildCandidates(cat, captures, site, { ...opts, magLimit: 3.2 });
    res = run(cands);
    res.fainter = true;
  }
  return res;
}

// The J2000 coordinates to send with align.add for candidate `c` identified at capture number `k`.
export function alignCoords(c, k) {
  if (c.kind === 'planet') return { ra: c.raAt[k], dec: c.decAt[k], name: c.name };
  return { ra: c.ra, dec: c.dec, pmra: c.pmra || 0, pmdec: c.pmdec || 0, name: c.name };
}

// Bright stars near a J2000 position (for a sync when the scope is already roughly aligned).
export function brightNear(cat, ra, dec, { maxSep = 6, magLimit = 3.5, limit = 5 } = {}) {
  const s = cat.stars;
  const v = [Math.cos(D2R * dec) * Math.cos(D2R * ra), Math.cos(D2R * dec) * Math.sin(D2R * ra), Math.sin(D2R * dec)];
  const out = [];
  for (let i = 0; i < s.n; i++) {
    if (s.mag[i] > magLimit) continue;
    const sep = sepVec(v, [s.vec[i * 3], s.vec[i * 3 + 1], s.vec[i * 3 + 2]]);
    if (sep <= maxSep) out.push({ index: i, sep, mag: s.mag[i] });
  }
  out.sort((x, y) => x.sep + 2 * x.mag - (y.sep + 2 * y.mag));
  return out.slice(0, limit);
}

// Bright stars (and bright planets) above the horizon now, for "I know which star this is".
export function brightStarsUp(cat, ms, site, { magLimit = 2.6, minAlt = 8 } = {}) {
  const f = makeFrame(ms, site.lat, site.lon);
  const s = cat.stars;
  const out = [];
  const kept = [];
  for (let i = 0; i < s.n; i++) {
    if (s.mag[i] > magLimit) continue;
    const vj = [s.vec[i * 3], s.vec[i * 3 + 1], s.vec[i * 3 + 2]];
    if (kept.some((k) => dot(k, vj) > Math.cos(D2R / 60))) continue;
    kept.push(vj);
    const h = azAltOf(mul3(f.m, vj));
    if (h.alt < minAlt) continue;
    out.push({
      kind: 'star', index: i, name: s.name[i] || s.desig[i], desig: s.desig[i], mag: s.mag[i],
      ra: s.ra[i], dec: s.dec[i], pmra: s.pmra[i], pmdec: s.pmdec[i], az: h.az, alt: h.alt,
    });
  }
  for (const body of ['Venus', 'Mars', 'Jupiter', 'Saturn']) {
    const info = bodyInfo(body, ms, site, f);
    if (info.alt < minAlt || info.mag > 1.8) continue;
    out.push({ kind: 'planet', body, name: body, mag: info.mag, ra: info.ra, dec: info.dec, az: info.az, alt: info.alt });
  }
  return out;
}
