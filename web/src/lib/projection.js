// Sky chart projection: stereographic, centred on a horizontal direction (az0, alt0), zenith up.
// Conformal (constellation shapes stay right), good from a 1° finder view to the whole sky.
import { D2R, clamp, dot, wrap360, azAltOf, vecAzAlt } from './vec.js';

export const MIN_FOV = 0.5;
export const MAX_FOV = 220;

// view: {az, alt, fov (degrees across the larger screen dimension... we use the width), w, h}
export function makeProjector(view) {
  const az = view.az * D2R, alt = clamp(view.alt, -90, 90) * D2R;
  const c = [Math.sin(az) * Math.cos(alt), Math.cos(az) * Math.cos(alt), Math.sin(alt)];
  const right = [Math.cos(az), -Math.sin(az), 0];
  // up = right x c
  const up = [right[1] * c[2] - right[2] * c[1], right[2] * c[0] - right[0] * c[2], right[0] * c[1] - right[1] * c[0]];
  const w = view.w, h = view.h;
  const fov = clamp(view.fov, MIN_FOV, MAX_FOV);
  // Scale: half the width spans fov/2 on the sky. Stereographic radius = 2 tan(theta/2).
  const scale = (w / 2) / (2 * Math.tan((fov / 4) * D2R));
  const cx = w / 2, cy = h / 2;
  const out = [0, 0, 0];
  // Returns [x, y, z] where z = cos(angle from centre); x,y in pixels. Unusable when z < -0.9.
  function project(v) {
    const z = dot(v, c);
    const k = (2 * scale) / (1 + Math.max(z, -0.999));
    out[0] = cx + k * dot(v, right);
    out[1] = cy - k * dot(v, up);
    out[2] = z;
    return out;
  }
  function unproject(x, y) {
    const X = (x - cx) / (2 * scale), Y = (cy - y) / (2 * scale);
    const r2 = X * X + Y * Y;
    const z = (1 - r2) / (1 + r2), f = 2 / (1 + r2);
    const vx = X * f, vy = Y * f;
    return [vx * right[0] + vy * up[0] + z * c[0], vx * right[1] + vy * up[1] + z * c[1], vx * right[2] + vy * up[2] + z * c[2]];
  }
  // Pixels per degree at the centre.
  const pxPerDeg = scale * D2R;
  // Minimum dot product for a point to be on screen (with margin): angle of the screen corner.
  const cornerAngle = 4 * Math.atan(Math.hypot(w, h) / 2 / (2 * scale)) / D2R;
  const minDot = Math.cos(Math.min(179, cornerAngle / 2 + 2) * D2R);
  return { project, unproject, scale, pxPerDeg, center: c, right, up, w, h, cx, cy, fov, minDot };
}

// Pan by a pixel drag: returns a new {az, alt} for the view centre.
export function panView(view, dx, dy) {
  const p = makeProjector(view);
  const degPerPx = 1 / p.pxPerDeg;
  // Horizontal drag rotates azimuth (scaled for altitude so it feels natural near the zenith).
  const cosAlt = Math.max(Math.cos(view.alt * D2R), 0.25);
  return {
    az: wrap360(view.az - (dx * degPerPx) / cosAlt),
    alt: clamp(view.alt + dy * degPerPx, -20, 90),
  };
}

// Zoom keeping the sky point under (px, py) fixed (approximately).
export function zoomView(view, factor, px, py) {
  const fov = clamp(view.fov / factor, MIN_FOV, MAX_FOV);
  const before = makeProjector(view).unproject(px, py);
  const nv = { ...view, fov };
  const after = makeProjector(nv).unproject(px, py);
  const hb = azAltOf(before), ha = azAltOf(after);
  let daz = hb.az - ha.az;
  if (daz > 180) daz -= 360;
  if (daz < -180) daz += 360;
  return { ...nv, az: wrap360(nv.az + daz), alt: clamp(nv.alt + (hb.alt - ha.alt), -20, 90) };
}

// Centre on a horizontal position, keeping the zoom.
export function centreOn(view, az, alt) {
  return { ...view, az: wrap360(az), alt: clamp(alt, -20, 90) };
}

// Clip a polyline/polygon (list of unit vectors) against the half-space dot(v, c) >= minDot,
// inserting points on the boundary. Returns a list of runs (arrays of vectors).
export function clipRuns(pts, c, minDot) {
  const runs = [];
  let cur = [];
  for (let i = 0; i < pts.length; i++) {
    const v = pts[i];
    const inside = dot(v, c) >= minDot;
    if (i > 0) {
      const p = pts[i - 1];
      const pin = dot(p, c) >= minDot;
      if (pin !== inside) {
        // Intersection along the chord (good enough for short segments).
        const dp = dot(p, c), dv = dot(v, c);
        const t = (minDot - dp) / (dv - dp);
        const q = [p[0] + (v[0] - p[0]) * t, p[1] + (v[1] - p[1]) * t, p[2] + (v[2] - p[2]) * t];
        const l = Math.hypot(q[0], q[1], q[2]) || 1;
        const qn = [q[0] / l, q[1] / l, q[2] / l];
        if (pin) {
          cur.push(qn);
          runs.push(cur);
          cur = [];
        } else {
          cur = [qn];
        }
      }
    }
    if (inside) cur.push(v);
  }
  if (cur.length) runs.push(cur);
  return runs;
}


// The ground (everything below the local horizon H(az), degrees) as screen polygons to fill:
// {all: true} when the whole screen is ground, else {loops, invert}: fill the loops, or with
// `invert` the screen minus the loops (even-odd). The horizon is clipped to the visible cap and
// closed along the cap's edge (a circle around the screen centre, just outside the screen) on the
// ground side, so it stays right when part of the horizon is behind the viewer.
export function groundShape(p, H, step = 1) {
  const c = p.center, d0 = p.minDot;
  const n = Math.round(360 / step);
  const pts = [];
  for (let i = 0; i < n; i++) pts.push(vecAzAlt(i * step, H(i * step)));
  const xy = (v) => {
    const s = p.project(v);
    return [s[0], s[1]];
  };
  // Which side of the horizon line (walked with increasing azimuth) the ground is on, on screen.
  const ref = azAltOf(c);
  const a0 = clamp(ref.alt, -60, 60);
  const q0 = xy(vecAzAlt(ref.az, a0)), q1 = xy(vecAzAlt(ref.az + 0.1, a0)), q2 = xy(vecAzAlt(ref.az, a0 - 0.1));
  const side = Math.sign((q1[0] - q0[0]) * (q2[1] - q0[1]) - (q1[1] - q0[1]) * (q2[0] - q0[0])) || 1;
  const first = pts.findIndex((v) => dot(v, c) < d0);
  if (first < 0) {
    // The whole horizon is in view: one closed curve with the ground inside or outside it.
    const loop = pts.map(xy);
    let area = 0;
    for (let i = 0; i < n; i++) {
      const a = loop[i], b = loop[(i + 1) % n];
      area += a[0] * b[1] - b[0] * a[1];
    }
    return { loops: [loop], invert: Math.sign(area) !== side };
  }
  // Start outside the cap so every clipped run enters and leaves through its edge.
  const seq = [];
  for (let k = 0; k <= n; k++) seq.push(pts[(first + k) % n]);
  const ang = (q) => Math.atan2(q[1] - p.cy, q[0] - p.cx);
  const runs = clipRuns(seq, c, d0)
    .filter((r) => r.length >= 2)
    .map((r) => {
      const s = r.map(xy);
      return { s, a: ang(s[0]), b: ang(s[s.length - 1]) };
    });
  if (!runs.length) {
    const h = azAltOf(c);
    return h.alt < H(h.az) ? { all: true } : { loops: [] };
  }
  // From where a run leaves the cap, follow the edge (ground side) to the next run's entry.
  const R = 2 * p.scale * Math.tan(Math.acos(d0) / 2);
  const TAU = 2 * Math.PI;
  const used = runs.map(() => false);
  const loops = [];
  for (let k0 = 0; k0 < runs.length; k0++) {
    if (used[k0]) continue;
    const loop = [];
    let k = k0;
    for (let guard = 0; guard <= runs.length; guard++) {
      used[k] = true;
      for (const q of runs[k].s) loop.push(q);
      const b = runs[k].b;
      let next = k0, best = Infinity;
      for (let j = 0; j < runs.length; j++) {
        if (used[j] && j !== k0) continue;
        const d = ((((runs[j].a - b) * side) % TAU) + TAU) % TAU;
        if (d < best) {
          best = d;
          next = j;
        }
      }
      const steps = Math.max(1, Math.ceil(best / 0.05));
      for (let t = 1; t < steps; t++) {
        const ph = b + side * best * (t / steps);
        loop.push([p.cx + R * Math.cos(ph), p.cy + R * Math.sin(ph)]);
      }
      if (next === k0) break;
      k = next;
    }
    loops.push(loop);
  }
  return { loops, invert: false };
}
