// Angles and 3-D unit vectors. Pure functions, degrees at the API.
//
// Horizontal frame: x = east, y = north, z = up (azimuth from north through east).
// Equatorial frame: x = RA 0h on the equator, y = RA 6h, z = north pole.

export const D2R = Math.PI / 180;
export const R2D = 180 / Math.PI;

export const clamp = (x, lo, hi) => (x < lo ? lo : x > hi ? hi : x);
export const wrap360 = (d) => ((d % 360) + 360) % 360;
export const wrap180 = (d) => {
  const w = wrap360(d);
  return w > 180 ? w - 360 : w;
};

export function vecAzAlt(az, alt) {
  const a = az * D2R, h = alt * D2R, c = Math.cos(h);
  return [c * Math.sin(a), c * Math.cos(a), Math.sin(h)];
}

export function azAltOf(v) {
  const az = wrap360(Math.atan2(v[0], v[1]) * R2D);
  const alt = Math.atan2(v[2], Math.hypot(v[0], v[1])) * R2D;
  return { az, alt };
}

export function vecRaDec(ra, dec) {
  const a = ra * D2R, d = dec * D2R, c = Math.cos(d);
  return [c * Math.cos(a), c * Math.sin(a), Math.sin(d)];
}

export function raDecOf(v) {
  return {
    ra: wrap360(Math.atan2(v[1], v[0]) * R2D),
    dec: Math.atan2(v[2], Math.hypot(v[0], v[1])) * R2D,
  };
}

export const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
export const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
export const len = (a) => Math.hypot(a[0], a[1], a[2]);
export function normalize(a) {
  const l = len(a) || 1;
  return [a[0] / l, a[1] / l, a[2] / l];
}

// Angle between two vectors in degrees (accurate for small and large angles).
export function sepVec(a, b) {
  return Math.atan2(len(cross(a, b)), dot(a, b)) * R2D;
}

// Angular separation of two RA/Dec (or az/alt) positions, degrees.
export function sepRaDec(ra1, dec1, ra2, dec2) {
  return sepVec(vecRaDec(ra1, dec1), vecRaDec(ra2, dec2));
}
export function sepAzAlt(az1, alt1, az2, alt2) {
  return sepVec(vecAzAlt(az1, alt1), vecAzAlt(az2, alt2));
}

// 3x3 matrices as flat arrays, row-major.
export function mul3(m, v) {
  return [
    m[0] * v[0] + m[1] * v[1] + m[2] * v[2],
    m[3] * v[0] + m[4] * v[1] + m[5] * v[2],
    m[6] * v[0] + m[7] * v[1] + m[8] * v[2],
  ];
}
// Transposed product (inverse of a rotation).
export function mulT3(m, v) {
  return [
    m[0] * v[0] + m[3] * v[1] + m[6] * v[2],
    m[1] * v[0] + m[4] * v[1] + m[7] * v[2],
    m[2] * v[0] + m[5] * v[1] + m[8] * v[2],
  ];
}
export function matMul(a, b) {
  const r = new Array(9);
  for (let i = 0; i < 3; i++)
    for (let j = 0; j < 3; j++) r[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
  return r;
}
export function rotX(deg) {
  const c = Math.cos(deg * D2R), s = Math.sin(deg * D2R);
  return [1, 0, 0, 0, c, s, 0, -s, c];
}
export function rotY(deg) {
  const c = Math.cos(deg * D2R), s = Math.sin(deg * D2R);
  return [c, 0, -s, 0, 1, 0, s, 0, c];
}
export function rotZ(deg) {
  const c = Math.cos(deg * D2R), s = Math.sin(deg * D2R);
  return [c, s, 0, -s, c, 0, 0, 0, 1];
}
// Rotation about an arbitrary unit axis by `deg` (right-handed, active).
export function rotAxis(axis, deg) {
  const [x, y, z] = normalize(axis);
  const c = Math.cos(deg * D2R), s = Math.sin(deg * D2R), t = 1 - c;
  return [
    t * x * x + c, t * x * y - s * z, t * x * z + s * y,
    t * x * y + s * z, t * y * y + c, t * y * z - s * x,
    t * x * z - s * y, t * y * z + s * x, t * z * z + c,
  ];
}

// Spherical linear interpolation between unit vectors.
export function slerp(a, b, f) {
  const d = clamp(dot(a, b), -1, 1);
  const w = Math.acos(d);
  if (w < 1e-9) return a.slice();
  const s = Math.sin(w);
  const k1 = Math.sin((1 - f) * w) / s, k2 = Math.sin(f * w) / s;
  return [a[0] * k1 + b[0] * k2, a[1] * k1 + b[1] * k2, a[2] * k1 + b[2] * k2];
}
