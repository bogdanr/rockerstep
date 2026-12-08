// The user's local horizon: a list of [az, alt] points (degrees) recorded along roofs and trees.
import { wrap360 } from './vec.js';

// Sorted, deduplicated copy (az in 0..360).
export function normalizeHorizon(points) {
  if (!Array.isArray(points)) return [];
  const pts = points
    .filter((p) => Array.isArray(p) && isFinite(p[0]) && isFinite(p[1]))
    .map((p) => [wrap360(p[0]), Math.max(-5, Math.min(89, p[1]))])
    .sort((a, b) => a[0] - b[0]);
  const out = [];
  for (const p of pts) {
    if (out.length && Math.abs(out[out.length - 1][0] - p[0]) < 0.05) out[out.length - 1] = p;
    else out.push(p);
  }
  return out;
}

// Altitude of the local horizon at azimuth `az` (linear between points, wrapping at north).
// `flat` is the minimum (the mount's horizon setting) used where no points exist.
export function horizonAlt(points, az, flat = 0) {
  if (!points || points.length === 0) return flat;
  if (points.length === 1) return Math.max(flat, points[0][1]);
  const a = wrap360(az);
  let i = 0;
  while (i < points.length && points[i][0] < a) i++;
  const p1 = points[(i - 1 + points.length) % points.length];
  const p2 = points[i % points.length];
  let span = wrap360(p2[0] - p1[0]);
  if (span === 0) span = 360;
  const f = wrap360(a - p1[0]) / span;
  return Math.max(flat, p1[1] + (p2[1] - p1[1]) * f);
}

// A fast lookup table (1° steps) for many queries.
export function horizonTable(points, flat = 0) {
  const t = new Float32Array(361);
  for (let i = 0; i <= 360; i++) t[i] = horizonAlt(points, i, flat);
  return (az) => {
    const a = wrap360(az);
    const i = Math.floor(a);
    return t[i] + (t[i + 1] - t[i]) * (a - i);
  };
}

// First time at or after `ms` when something is above the horizon: `posAt(ms)` gives its {az, alt},
// `horizonFn(az)` the horizon's altitude there. Coarse steps, then bisection to ~20 s.
// null when it stays below for `maxMs` (e.g. a southern star that never rises here).
export function nextAbove(posAt, horizonFn, ms, { stepMs = 600000, maxMs = 36 * 3600000 } = {}) {
  const above = (t) => {
    const p = posAt(t);
    return p.alt > horizonFn(p.az);
  };
  if (above(ms)) return ms;
  let lo = ms;
  for (let t = ms + stepMs; t <= ms + maxMs; t += stepMs) {
    if (above(t)) {
      let hi = t;
      while (hi - lo > 20000) {
        const mid = (lo + hi) / 2;
        if (above(mid)) hi = mid;
        else lo = mid;
      }
      return hi;
    }
    lo = t;
  }
  return null;
}
