// Sun, Moon and planets (astronomy-engine), twilight and rise/set times.
// Positions are returned as J2000 RA/Dec (topocentric, astrometric: no aberration, the telescope
// adds it) so they go through the same frame maths as catalogue stars.
import * as A from '../../vendor/astronomy.mjs';
import { R2D, wrap360 } from './vec.js';
import { makeFrame, frameAltAz, refraction } from './coords.js';

export const PLANETS = ['Mercury', 'Venus', 'Mars', 'Jupiter', 'Saturn', 'Uranus', 'Neptune'];
export const BODIES = ['Sun', 'Moon', ...PLANETS];

// Equatorial radius, km (for apparent size).
const RADIUS_KM = {
  Sun: 695700, Moon: 1737.4, Mercury: 2439.7, Venus: 6051.8, Mars: 3396.2, Jupiter: 71492,
  Saturn: 60268, Uranus: 25559, Neptune: 24764,
};
const AU_KM = 149597870.7;

const obsCache = new Map();
export function observer(site) {
  const k = `${site.lat},${site.lon},${site.elev || 0}`;
  let o = obsCache.get(k);
  if (!o) {
    o = new A.Observer(site.lat, site.lon, site.elev || 0);
    obsCache.set(k, o);
    if (obsCache.size > 8) obsCache.delete(obsCache.keys().next().value);
  }
  return o;
}

// J2000 RA/Dec (degrees) of a body seen from the site at `ms`.
export function bodyRaDec(body, ms, site) {
  const eq = A.Equator(body, new Date(ms), observer(site), false, false);
  return { ra: wrap360(eq.ra * 15), dec: eq.dec, distAu: eq.dist };
}

// Full description of a body now: position, alt/az, magnitude, size, phase.
export function bodyInfo(body, ms, site, frame) {
  const f = frame || makeFrame(ms, site.lat, site.lon);
  const p = bodyRaDec(body, ms, site);
  const h = frameAltAz(f, p.ra, p.dec);
  let mag = null, illum = 1, phaseAngle = 0;
  try {
    const il = A.Illumination(body, new Date(ms));
    mag = il.mag;
    illum = body === 'Sun' ? 1 : il.phase_fraction;
    phaseAngle = il.phase_angle;
  } catch (e) {
    /* not available for this body */
  }
  const diam = (2 * Math.atan(RADIUS_KM[body] / (p.distAu * AU_KM)) * R2D * 3600); // arcsec
  return {
    body, ra: p.ra, dec: p.dec, distAu: p.distAu, az: h.az, alt: h.alt,
    altApp: h.alt + refraction(h.alt), mag, illum, phaseAngle, diam,
  };
}

// Moon phase: 0 new, 90 first quarter, 180 full, 270 last quarter.
export function moonPhase(ms) {
  const deg = A.MoonPhase(new Date(ms));
  const illum = (1 - Math.cos(deg * Math.PI / 180)) / 2;
  let name;
  if (deg < 10 || deg > 350) name = 'new Moon';
  else if (deg < 80) name = 'waxing crescent';
  else if (deg < 100) name = 'first quarter';
  else if (deg < 170) name = 'waxing gibbous';
  else if (deg < 190) name = 'full Moon';
  else if (deg < 260) name = 'waning gibbous';
  else if (deg < 280) name = 'last quarter';
  else name = 'waning crescent';
  return { deg, illum, name, waxing: deg < 180 };
}

export function sunAlt(ms, site) {
  return bodyInfo('Sun', ms, site).alt;
}

const toMs = (t) => (t ? t.date.getTime() : null);

// Next rise / set of a body after `ms` within `days`. Returns ms or null.
export function nextRise(body, ms, site, days = 1.5) {
  return toMs(A.SearchRiseSet(body, observer(site), +1, new Date(ms), days));
}
export function nextSet(body, ms, site, days = 1.5) {
  return toMs(A.SearchRiseSet(body, observer(site), -1, new Date(ms), days));
}
export function nextTransitBody(body, ms, site) {
  const r = A.SearchHourAngle(body, observer(site), 0, new Date(ms), +1);
  return r ? r.time.date.getTime() : null;
}

// The night that contains `ms` (or the coming night if it is daytime):
// {dusk, dawn} for astronomical (-18°), nautical (-12°) and civil (-6°) twilight; null when the Sun
// never gets that low. `dark` tells if it is astronomically dark at `ms`.
export function nightWindow(ms, site) {
  const obs = observer(site);
  const nowAlt = sunAlt(ms, site);
  const out = { sunAlt: nowAlt };
  for (const [key, alt] of [['astro', -18], ['nautical', -12], ['civil', -6]]) {
    let dusk, dawn;
    if (nowAlt < alt) {
      dusk = toMs(A.SearchAltitude('Sun', obs, -1, new Date(ms), -1.1, alt));
      dawn = toMs(A.SearchAltitude('Sun', obs, +1, new Date(ms), 1.1, alt));
    } else {
      dusk = toMs(A.SearchAltitude('Sun', obs, -1, new Date(ms), 1.1, alt));
      dawn = dusk ? toMs(A.SearchAltitude('Sun', obs, +1, new Date(dusk), 1.1, alt)) : null;
    }
    out[key] = dusk || dawn ? { dusk, dawn } : null;
  }
  out.dark = nowAlt < -18;
  return out;
}

// How dark the sky is at a given Sun altitude: 0 = day ... 1 = fully dark.
export function darkness(sunAltDeg) {
  if (sunAltDeg >= -4) return 0;
  if (sunAltDeg <= -18) return 1;
  return (-4 - sunAltDeg) / 14;
}
