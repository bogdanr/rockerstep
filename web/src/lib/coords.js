// Time, sidereal time, precession, J2000 <-> horizontal, refraction.
// Accuracy goal: better than 1' (nutation and aberration, ~40" together, are ignored: the telescope
// does the precise apparent-place maths itself; this is for charts, lists and star identification).
import { D2R, R2D, clamp, wrap360, vecRaDec, raDecOf, azAltOf, vecAzAlt, mul3, mulT3, matMul, rotY, rotZ } from './vec.js';

export const DAY_MS = 86400000;
export const J2000_MS = 946728000000; // 2000-01-01T12:00:00Z

export const julianDate = (ms) => ms / DAY_MS + 2440587.5;
export const centuriesJ2000 = (ms) => (ms - J2000_MS) / (DAY_MS * 36525);

// Greenwich mean sidereal time, degrees (IAU 1982; UT1 ~ UTC).
export function gmst(ms) {
  const d = (ms - J2000_MS) / DAY_MS;
  const t = d / 36525;
  return wrap360(280.46061837 + 360.98564736629 * d + 0.000387933 * t * t - (t * t * t) / 38710000);
}
// Local sidereal time, degrees. lon east positive.
export const lst = (ms, lon) => wrap360(gmst(ms) + lon);

// Precession matrix J2000 mean equator -> mean equator of date (IAU 1976 angles).
export function precessionMatrix(ms) {
  const t = centuriesJ2000(ms);
  const zeta = (2306.2181 * t + 0.30188 * t * t + 0.017998 * t * t * t) / 3600;
  const z = (2306.2181 * t + 1.09468 * t * t + 0.018203 * t * t * t) / 3600;
  const theta = (2004.3109 * t - 0.42665 * t * t - 0.041833 * t * t * t) / 3600;
  return matMul(rotZ(-z), matMul(rotY(theta), rotZ(-zeta)));
}

// Proper motion from J2000 to `ms`. pmra includes cos(dec); both in mas/yr.
export function applyProperMotion(ra, dec, pmra, pmdec, ms) {
  if (!pmra && !pmdec) return { ra, dec };
  const years = (ms - J2000_MS) / (DAY_MS * 365.25);
  const c = Math.max(Math.cos(dec * D2R), 1e-6);
  return {
    ra: wrap360(ra + (pmra * years) / 3.6e6 / c),
    dec: clamp(dec + (pmdec * years) / 3.6e6, -90, 90),
  };
}

// Matrix equatorial-of-date -> horizontal (x east, y north, z up) for latitude and LST (degrees).
export function horizonMatrix(lat, lstDeg) {
  const f = lat * D2R, th = lstDeg * D2R;
  const sf = Math.sin(f), cf = Math.cos(f), st = Math.sin(th), ct = Math.cos(th);
  return [-st, ct, 0, -sf * ct, -sf * st, cf, cf * ct, cf * st, sf];
}

// A "sky frame": everything needed to turn J2000 positions into horizontal ones at one moment.
export function makeFrame(ms, lat, lon) {
  const l = lst(ms, lon);
  const m = matMul(horizonMatrix(lat, l), precessionMatrix(ms));
  return { ms, lat, lon, lst: l, m };
}

// J2000 unit vector -> horizontal unit vector (geometric, no refraction).
export const frameVec = (frame, vJ) => mul3(frame.m, vJ);
// J2000 RA/Dec -> {az, alt} (geometric).
export const frameAltAz = (frame, ra, dec) => azAltOf(mul3(frame.m, vecRaDec(ra, dec)));
// Horizontal -> J2000 RA/Dec.
export const frameRaDec = (frame, az, alt) => raDecOf(mulT3(frame.m, vecAzAlt(az, alt)));

// One-off conversions.
export function altAz(ra, dec, ms, lat, lon) {
  return frameAltAz(makeFrame(ms, lat, lon), ra, dec);
}
export function raDec(az, alt, ms, lat, lon) {
  return frameRaDec(makeFrame(ms, lat, lon), az, alt);
}

// Atmospheric refraction (Saemundsson), degrees to add to a true altitude. 10 °C, 1010 hPa.
export function refraction(altTrue) {
  if (altTrue < -1.5) return 0;
  const h = Math.max(altTrue, -1.5);
  return 1.02 / Math.tan((h + 10.3 / (h + 5.11)) * D2R) / 60;
}
// Apparent (seen) altitude from a true one, and back.
export const apparentAlt = (altTrue) => altTrue + refraction(altTrue);
export function trueAlt(altApp) {
  let t = altApp;
  for (let i = 0; i < 8; i++) t = altApp - refraction(t);
  return t;
}

// Hour angle (degrees, -180..180) of a J2000 position at `ms` (precession applied).
export function hourAngle(ra, dec, ms, lon) {
  const v = mul3(precessionMatrix(ms), vecRaDec(ra, dec));
  const { ra: raNow } = raDecOf(v);
  let h = wrap360(lst(ms, lon) - raNow);
  return h > 180 ? h - 360 : h;
}

// Time (ms) of the next upper transit (meridian crossing) after `ms` for a fixed J2000 position.
export function nextTransit(ra, dec, ms, lon) {
  const h = hourAngle(ra, dec, ms, lon); // degrees past the meridian
  const siderealRate = 360.98564736629 / DAY_MS; // deg per ms
  let dt = (-h) / siderealRate;
  if (dt < 0) dt += 360 / siderealRate;
  return ms + dt;
}

// Altitude at upper transit (degrees), geometric.
export const transitAlt = (dec, lat) => 90 - Math.abs(lat - dec);

// Hour angle (deg, 0..180) at which a star with declination `dec` reaches altitude `h0`,
// or null if it never does (always above: 'up', never above: 'down').
export function hourAngleAtAlt(dec, lat, h0) {
  const d = dec * D2R, f = lat * D2R;
  const c = (Math.sin(h0 * D2R) - Math.sin(f) * Math.sin(d)) / (Math.cos(f) * Math.cos(d));
  if (c <= -1) return 'up';
  if (c >= 1) return 'down';
  return Math.acos(c) * R2D;
}
