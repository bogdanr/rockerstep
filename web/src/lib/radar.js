// Push-to radar: where to draw the target dot and what to tell the user.
// The scope is at the centre; the dot moves toward the centre as the scope approaches.
// Distance uses a log scale so both "90° away" and "10′ away" are readable.
import { D2R, clamp } from './vec.js';
import { fmtAngle } from './format.js';

export const MAX_DEG = 180;

// Radius (0..1) for a distance in degrees. The eyepiece field occupies the inner `inner` part.
export function radarRadius(dist, field, inner = 0.2) {
  const f = Math.max(field || 0.25, 0.02);
  if (dist <= f) return inner * (dist / f);
  return clamp(inner + ((1 - inner) * Math.log(dist / f)) / Math.log(MAX_DEG / f), 0, 1);
}

// Rings to draw: the eyepiece field plus round numbers, with their radii.
export function radarRings(field, inner = 0.2) {
  const rings = [{ deg: field, r: inner, label: 'field', field: true }];
  for (const d of [1, 5, 20, 90]) if (d > field * 1.5) rings.push({ deg: d, r: radarRadius(d, field, inner), label: `${d}°` });
  return rings;
}

function amountText(deg) {
  return fmtAngle(Math.abs(deg));
}

// target: state.mount.target {dAz, dAlt, dist, inField, alt}; field: radius in degrees.
export function radarModel(target, field, inner = 0.2) {
  if (!target || target.dAz == null) return null;
  const alt = target.alt ?? 0;
  // On-sky components (degrees), x to the right (increasing azimuth), y up.
  const sx = target.dAz * Math.cos(clamp(alt, -89, 89) * D2R);
  const sy = target.dAlt;
  const dist = target.dist ?? Math.hypot(sx, sy);
  const r = radarRadius(dist, field, inner);
  const n = Math.hypot(sx, sy) || 1;
  const x = (sx / n) * r, y = (sy / n) * r;
  // Instructions use the axis amounts: that is how far each axis must physically turn.
  const tiny = Math.max(field * 0.25, 0.02);
  const h = Math.abs(target.dAz) * Math.cos(clamp(alt, -89, 89) * D2R) < tiny
    ? null
    : { dir: target.dAz > 0 ? 'right' : 'left', deg: Math.abs(target.dAz), text: `${target.dAz > 0 ? 'Right' : 'Left'} ${amountText(target.dAz)}` };
  const v = Math.abs(target.dAlt) < tiny
    ? null
    : { dir: target.dAlt > 0 ? 'up' : 'down', deg: Math.abs(target.dAlt), text: `${target.dAlt > 0 ? 'Up' : 'Down'} ${amountText(target.dAlt)}` };
  return {
    x, y, r, dist, distText: fmtAngle(dist), inField: !!target.inField,
    near: dist < field * 4, h, v, angle: Math.atan2(sx, sy),
  };
}
