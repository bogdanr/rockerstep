// Formatting for people: coordinates, angles, durations, times, directions.
import { wrap360 } from './vec.js';

const pad = (n, w = 2) => String(n).padStart(w, '0');
const MINUS = '−';
const sign = (x) => (x < 0 ? MINUS : '+');

// 250.42 -> "16h 41m 41s"
export function fmtRA(deg, { seconds = true } = {}) {
  if (deg == null || !isFinite(deg)) return '—';
  let t = Math.round((wrap360(deg) / 15) * (seconds ? 3600 : 60));
  const total = seconds ? 24 * 3600 : 24 * 60;
  t %= total;
  if (seconds) return `${Math.floor(t / 3600)}h ${pad(Math.floor(t / 60) % 60)}m ${pad(t % 60)}s`;
  return `${Math.floor(t / 60)}h ${pad(t % 60)}m`;
}

// 36.4603 -> "+36° 27′ 37″"
export function fmtDec(deg, { seconds = true } = {}) {
  if (deg == null || !isFinite(deg)) return '—';
  const unit = seconds ? 3600 : 60;
  const t = Math.round(Math.abs(deg) * unit);
  const d = Math.floor(t / unit);
  const m = Math.floor(t / (unit / 60)) % 60;
  if (!seconds) return `${sign(deg)}${d}° ${pad(m)}′`;
  return `${sign(deg)}${d}° ${pad(m)}′ ${pad(t % 60)}″`;
}

// Plain degrees: 55.31 -> "55.3°"
export function fmtDeg(deg, digits = 1) {
  if (deg == null || !isFinite(deg)) return '—';
  const s = Math.abs(deg).toFixed(digits);
  return `${deg < 0 && Number(s) !== 0 ? MINUS : ''}${s}°`;
}
export function fmtSignedDeg(deg, digits = 1) {
  if (deg == null || !isFinite(deg)) return '—';
  const s = Math.abs(deg).toFixed(digits);
  return `${Number(s) === 0 ? '' : sign(deg)}${s}°`;
}

// An angle given in degrees, in the most readable unit: 12.3° / 4.5° / 25′ / 40″
export function fmtAngle(deg) {
  if (deg == null || !isFinite(deg)) return '—';
  const a = Math.abs(deg);
  if (a >= 10) return `${Math.round(a)}°`;
  if (a >= 1) return `${a.toFixed(1)}°`;
  if (a * 60 >= 1) return `${Math.round(a * 60)}′`;
  return `${Math.round(a * 3600)}″`;
}

// Arcminutes: 3.24 -> "3.2′", 0.4 -> "24″", 75 -> "1.3°"
export function fmtArcmin(am) {
  if (am == null || !isFinite(am)) return '—';
  if (am >= 60) return `${(am / 60).toFixed(1)}°`;
  if (am >= 10) return `${Math.round(am)}′`;
  if (am >= 1) return `${am.toFixed(1)}′`;
  return `${Math.round(am * 60)}″`;
}

// Object size from major/minor axes in arcminutes.
export function fmtSize(maj, min) {
  if (!maj) return '';
  const one = (a) => (a >= 60 ? `${(a / 60).toFixed(1)}°` : a >= 10 ? `${Math.round(a)}′` : a >= 1 ? `${a.toFixed(1)}′` : `${Math.round(a * 60)}″`);
  if (!min || Math.abs(min - maj) / maj < 0.15) return one(maj);
  return `${one(maj)} × ${one(min)}`;
}

export function fmtMag(m) {
  if (m == null || !isFinite(m)) return '';
  return `mag ${m < 0 ? MINUS : ''}${Math.abs(m).toFixed(1)}`;
}

// Minutes -> "45 min", "1 h 20 min", "3 h"
export function fmtDuration(min) {
  if (min == null || !isFinite(min)) return '—';
  const m = Math.max(0, Math.round(min));
  if (m < 60) return `${m} min`;
  const h = Math.floor(m / 60), r = m % 60;
  return r ? `${h} h ${r} min` : `${h} h`;
}

// Seconds -> "2 d 4 h", "3 h 12 min", "42 s"
export function fmtUptime(s) {
  if (s == null || !isFinite(s)) return '—';
  if (s < 60) return `${Math.round(s)} s`;
  if (s < 86400) return fmtDuration(s / 60);
  const d = Math.floor(s / 86400);
  return `${d} d ${Math.floor((s % 86400) / 3600)} h`;
}

// Clock time in the phone's time zone (or a given offset in minutes east of UTC).
export function fmtTime(ms, tzMin = null) {
  if (ms == null || !isFinite(ms)) return '—';
  if (tzMin == null) {
    const d = new Date(ms);
    return `${pad(d.getHours())}:${pad(d.getMinutes())}`;
  }
  const d = new Date(ms + tzMin * 60000);
  return `${pad(d.getUTCHours())}:${pad(d.getUTCMinutes())}`;
}

const MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
export function fmtDate(ms, tzMin = null) {
  if (ms == null || !isFinite(ms)) return '—';
  const d = tzMin == null ? new Date(ms) : new Date(ms + tzMin * 60000);
  const get = tzMin == null ? ['getDate', 'getMonth', 'getFullYear'] : ['getUTCDate', 'getUTCMonth', 'getUTCFullYear'];
  return `${d[get[0]]()} ${MONTHS[d[get[1]]()]} ${d[get[2]]()}`;
}

const DIRS8 = ['north', 'north-east', 'east', 'south-east', 'south', 'south-west', 'west', 'north-west'];
const DIRS8S = ['N', 'NE', 'E', 'SE', 'S', 'SW', 'W', 'NW'];
const DIRS16 = ['N', 'NNE', 'NE', 'ENE', 'E', 'ESE', 'SE', 'SSE', 'S', 'SSW', 'SW', 'WSW', 'W', 'WNW', 'NW', 'NNW'];
export const compassWord = (az) => DIRS8[Math.round(wrap360(az) / 45) % 8];
export const compass8 = (az) => DIRS8S[Math.round(wrap360(az) / 45) % 8];
export const compass16 = (az) => DIRS16[Math.round(wrap360(az) / 22.5) % 16];

// "high in the south", "low in the north-west", "overhead", "below the horizon"
export function skyPlace(az, alt) {
  if (alt == null || !isFinite(alt)) return '';
  if (alt < 0) return 'below the horizon';
  if (alt >= 80) return 'overhead';
  const where = `in the ${compassWord(az)}`;
  if (alt >= 55) return `high ${where}`;
  if (alt < 20) return `low ${where}`;
  return where;
}

export function fmtTemp(c, digits = 1) {
  if (c == null || !isFinite(c)) return '—';
  return `${c < 0 ? MINUS : ''}${Math.abs(c).toFixed(digits)} °C`;
}
export function fmtSigned(x, digits = 1, unit = '') {
  if (x == null || !isFinite(x)) return '—';
  const s = Math.abs(x).toFixed(digits);
  return `${Number(s) === 0 ? '' : sign(x)}${s}${unit}`;
}

// "3 minutes ago"-style for recent times.
export function fmtAgo(ms, now = Date.now()) {
  const s = Math.max(0, (now - ms) / 1000);
  if (s < 50) return 'just now';
  if (s < 3600) return `${Math.round(s / 60)} min ago`;
  if (s < 86400) return `${Math.round(s / 3600)} h ago`;
  return fmtDate(ms);
}

// Parse coordinates people type: "44.43, 26.1", "44°25'N 26°06'E", "33 52 S, 151 12 E", "44.43 26.1".
export function parseLatLon(text) {
  const t = String(text).trim().toUpperCase();
  let a, b;
  const byComma = t.split(/[,;]/);
  if (byComma.length === 2) [a, b] = byComma;
  else {
    const k = t.search(/[NS]/);
    if (k >= 0) {
      a = t.slice(0, k + 1);
      b = t.slice(k + 1);
    } else {
      const nums = t.match(/[-+]?\d+(?:\.\d+)?/g);
      if (!nums || nums.length !== 2) return null;
      [a, b] = nums;
    }
  }
  const one = (s, neg, max) => {
    s = s.trim();
    if (!s) return null;
    let sgn = s.includes(neg) ? -1 : 1;
    if (s.startsWith('-')) sgn = -sgn;
    const nums = s.replace(/[^\d.]+/g, ' ').trim().split(' ').filter(Boolean).map(Number);
    if (!nums.length || nums.length > 3 || nums.some((x) => !isFinite(x))) return null;
    const [d, m = 0, sec = 0] = nums;
    if (m >= 60 || sec >= 60) return null;
    const v = sgn * (d + m / 60 + sec / 3600);
    return Math.abs(v) <= max ? v : null;
  };
  const lat = one(a, 'S', 90), lon = one(b, 'W', 180);
  return lat == null || lon == null ? null : { lat, lon };
}
