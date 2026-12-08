// "Tonight": what is worth seeing from this site at a given time in a 16-inch, best first.
import { R2D, clamp, wrap360, mul3, sepVec, vecAzAlt } from './vec.js';
import { makeFrame, nextTransit, hourAngleAtAlt, transitAlt, DAY_MS } from './coords.js';
import { bodyInfo, moonPhase, nightWindow, darkness, PLANETS } from './sky.js';
import { describeDso, describePlanet, typeWords, DOUBLES, NOTES, ratingOf } from './describe.js';
import { dsoTitle, dsoCommonNames, starTitle } from './catalog.js';
import { skyPlace, fmtTime } from './format.js';

export const FILTERS = [
  ['all', 'All'], ['easy', 'Easy'], ['planets', 'Planets'], ['galaxies', 'Galaxies'], ['nebulae', 'Nebulae'],
  ['clusters', 'Clusters'], ['doubles', 'Double stars'], ['messier', 'Messier'], ['caldwell', 'Caldwell'],
  ['h400', 'Herschel 400'],
];

const GALAXY = new Set(['G', 'GPair', 'GTrpl', 'GGroup']);
const NEBULA = new Set(['PN', 'HII', 'EmN', 'RfN', 'Neb', 'SNR', 'Cl+N', 'DrkN']);
const CLUSTER = new Set(['GCl', 'OCl', '*Ass', 'Cl+N']);
const SKIP = new Set(['*', 'Nova', 'Other', '**']);
// Parts of objects that the list shows once under another entry.
const PARTS = new Set(['NGC 869', 'NGC 884', 'NGC 6995', 'NGC 4039', 'NGC 2238', 'NGC 2246', 'NGC 1982',
  'NGC 1435', 'NGC 1432', 'IC 349', 'NGC 1977', 'NGC 1980', 'NGC 1981', 'NGC 5195']);

// How sensitive each type is to moonlight and twilight (0 = not at all, 1 = very).
function skySensitivity(type, mag) {
  if (GALAXY.has(type)) return 1;
  if (type === 'HII' || type === 'EmN' || type === 'Neb' || type === 'RfN' || type === 'SNR' || type === 'DrkN') return 0.95;
  if (type === 'Cl+N') return 0.7;
  if (type === 'GCl') return 0.55;
  if (type === 'PN') return mag != null && mag < 10 ? 0.3 : 0.5;
  if (type === 'OCl' || type === '*Ass') return mag != null && mag < 7 ? 0.15 : 0.3;
  return 0.5;
}

// How well a 16-inch shows the object under a dark sky, 0..1.
export function telescopeVisibility(o) {
  const m = o.mag;
  const size = o.maj || 0;
  switch (o.type) {
    case 'G': case 'GPair': case 'GTrpl': case 'GGroup': {
      if (m == null) return 0.15;
      const vm = clamp((14.2 - m) / 5, 0, 1);
      let sb = o.sb;
      if (sb == null && size) sb = m + 2.5 * Math.log10(Math.max(1, (Math.PI / 4) * size * (o.min || size) * 3600));
      const vs = sb == null ? 0.5 : clamp((24.2 - sb) / 2.7, 0, 1);
      return 0.1 + 0.9 * (0.55 * vm + 0.45 * vs);
    }
    case 'GCl': return m == null ? 0.3 : clamp((12 - m) / 5, 0.05, 1);
    case 'OCl': {
      const v = m == null ? 0.3 : clamp((10.5 - m) / 5, 0.05, 1);
      return v * (size && size < 2 ? 0.6 : 1);
    }
    case '*Ass': return m == null ? 0.25 : clamp((8 - m) / 5, 0.05, 0.8);
    case 'PN': return m == null ? 0.3 : clamp((13.5 - m) / 4.5, 0.05, 1);
    case 'HII': case 'EmN': case 'Neb': case 'Cl+N': case 'SNR': case 'RfN': {
      // Catalogue magnitudes of big nebulae hide how faint they look per square arcminute.
      const v = m == null ? (size >= 10 ? 0.5 : 0.3) : clamp((11.5 - m) / 5, 0.1, 1);
      return size > 40 ? v * 0.55 : v;
    }
    case 'DrkN': return 0.15;
    default: return 0.05;
  }
}

function interest(o) {
  const key = o.m ? `M ${o.m}` : o.id;
  const r = ratingOf(o);
  if (r) return 0.85 + 0.12 * r;
  if (NOTES[key]) return 0.95;
  if (o.m) return 0.9;
  if (o.c) return 0.75;
  if (o.h400) return 0.6;
  if (o.name) return 0.55;
  return 0.22;
}

// Altitude factor: low objects are dimmer and blurrier.
function altFactor(alt) {
  if (alt < 15) return 0.25;
  return 0.4 + 0.6 * Math.pow(clamp((alt - 15) / 35, 0, 1), 0.8);
}

// Shared context for one moment. `horizonFn(az)` gives the local horizon altitude.
export function makeContext({ ms, site, horizonFn, flatHorizon = 0, seen }) {
  const frame = makeFrame(ms, site.lat, site.lon);
  const sun = bodyInfo('Sun', ms, site, frame);
  const moon = bodyInfo('Moon', ms, site, frame);
  const phase = moonPhase(ms);
  const night = nightWindow(ms, site);
  const moonSky = moon.alt > -2 ? phase.illum * clamp((moon.alt + 4) / 20, 0, 1) : 0;
  return {
    ms, site, frame, sun, moon, phase, night,
    dark: darkness(sun.alt), moonSky, moonVec: vecAzAlt(moon.az, moon.alt),
    horizonFn: horizonFn || (() => flatHorizon), seen: seen || new Set(),
  };
}

// When to look: {text, ms}. Uses the dark window of the night around ctx.ms.
export function bestTime(ra, dec, ctx, minAlt = 20) {
  const { site, ms } = ctx;
  const win = ctx.night.astro || ctx.night.nautical;
  const transit = nextTransit(ra, dec, ms - DAY_MS / 2, site.lon); // the transit nearest to now
  const tAlt = transitAlt(dec, site.lat);
  const h0 = hourAngleAtAlt(dec, site.lat, minAlt);
  const hoursFromTransit = (ms - transit) / 3600000;
  if (tAlt < minAlt) return { text: 'stays low tonight', ms: transit };
  // Times above minAlt around this transit.
  let riseMs = null, setMs = null;
  if (typeof h0 === 'number') {
    const halfMs = (h0 / 15) * 3600000 * 0.99727;
    riseMs = transit - halfMs;
    setMs = transit + halfMs;
  }
  if (Math.abs(hoursFromTransit) < 0.75) return { text: 'at its highest now', ms: transit };
  const dark = (t) => !win || ((win.dusk == null || t >= win.dusk) && (win.dawn == null || t <= win.dawn));
  if (hoursFromTransit < 0) {
    // Still rising.
    if (dark(transit)) return { text: `best around ${fmtTime(transit)}`, ms: transit };
    if (win && win.dawn && win.dawn > ms) return { text: `best before dawn, around ${fmtTime(win.dawn - 1800000)}`, ms: win.dawn - 1800000 };
    return { text: `highest at ${fmtTime(transit)}`, ms: transit };
  }
  // Past the meridian: getting lower.
  if (setMs != null && setMs - ms < 2.5 * 3600000) return { text: `getting low: see it before ${fmtTime(setMs)}`, ms: setMs };
  return { text: 'well placed now', ms };
}

function dsoItem(o, h, ctx) {
  const r = ratingOf(o);
  // Showpieces look better than their catalogue numbers suggest (bright cores, structure).
  const vis = r ? Math.max(telescopeVisibility(o), 0.55 + 0.15 * r) : telescopeVisibility(o);
  const sens = skySensitivity(o.type, o.mag);
  const fDark = clamp(1 - sens * (1 - ctx.dark) * 1.1, 0, 1) * (ctx.dark < 0.15 && sens > 0.2 ? 0.2 : 1);
  let fMoon = 1;
  if (ctx.moonSky > 0) {
    const d = sepVec(h.v, ctx.moonVec);
    const near = clamp((35 - d) / 30, 0, 1);
    fMoon = clamp(1 - sens * ctx.moonSky * (0.55 + 0.45 * near), 0.02, 1);
  }
  const size = o.maj || 0;
  const fSize = size > 90 && !r ? 0.8 : 1;
  const score = 100 * Math.pow(interest(o), 0.7) * vis * altFactor(h.alt) * fDark * fMoon * fSize;
  return { score, vis, fMoon };
}

// Rank everything visible at ctx.ms. `filter` from FILTERS. Returns items best first.
export function rankTonight(cat, ctx, { filter = 'all', limit = 60, includeLow = false } = {}) {
  const { frame } = ctx;
  const items = [];
  const wantSolar = filter === 'all' || filter === 'planets' || filter === 'easy';
  const wantDso = filter !== 'planets' && filter !== 'doubles';
  const wantDoubles = filter === 'all' || filter === 'doubles' || filter === 'easy';

  if (wantSolar) {
    for (const body of ['Moon', ...PLANETS]) {
      const info = body === 'Moon' ? ctx.moon : bodyInfo(body, ctx.ms, ctx.site, frame);
      const hz = ctx.horizonFn(info.az);
      if (info.alt < Math.max(hz, -0.5)) continue;
      if (body === 'Mercury' && ctx.dark > 0.9) continue;
      const brightness = body === 'Moon' ? 1 : clamp((7 - (info.mag ?? 6)) / 7, 0.15, 1);
      // The Moon and the bright planets lead the list when they are up; Uranus and Neptune (tiny
      // disks) are ranked with the deep-sky objects.
      const lead = body === 'Moon' || (info.mag ?? 9) < 3 ? 1000 : 0;
      const score = lead + (lead ? 300 * brightness : 75) * altFactor(info.alt) + (body === 'Moon' ? 50 : 0);
      if (filter === 'easy' && (info.mag ?? 9) > 3) continue;
      items.push({
        key: body === 'Moon' ? 'moon' : `planet:${body}`, kind: body === 'Moon' ? 'moon' : 'planet', body,
        title: body, name: body === 'Moon' ? ctx.phase.name : '', typeText: body === 'Moon' ? 'Moon' : 'planet',
        mag: info.mag, size: info.diam / 60, alt: info.alt, az: info.az, ra: info.ra, dec: info.dec,
        score, note: describePlanet(body, info), place: skyPlace(info.az, info.alt), solar: !!lead,
        low: info.alt < 15, seen: ctx.seen.has(body === 'Moon' ? 'moon' : `planet:${body}`),
      });
    }
  }

  if (wantDoubles) {
    const s = cat.stars;
    for (const [desig, sep, note, rating = 1] of DOUBLES) {
      const i = cat.starByDesig ? cat.starByDesig.get(desig) : findStar(s, desig);
      if (i == null) continue;
      const v = mul3(frame.m, [s.vec[i * 3], s.vec[i * 3 + 1], s.vec[i * 3 + 2]]);
      const alt = Math.asin(clamp(v[2], -1, 1)) * R2D, az = wrap360(Math.atan2(v[0], v[1]) * R2D);
      if (alt < Math.max(ctx.horizonFn(az), includeLow ? 0 : 12)) continue;
      const score = 100 * Math.pow(0.8 + 0.1 * rating, 0.7) * (0.6 + 0.1 * rating) * altFactor(alt) * (ctx.dark > 0.2 ? 1 : 0.8);
      const key = s.hip[i] ? `hip:${s.hip[i]}` : `star:${i}`;
      items.push({
        key, kind: 'star', index: i, title: starTitle(s, i), name: starTitle(s, i) !== desig ? desig : '',
        typeText: 'double star', mag: s.mag[i], sep, alt, az, ra: s.ra[i], dec: s.dec[i],
        score, note, place: skyPlace(az, alt), low: alt < 20, seen: ctx.seen.has(key), double: true,
      });
    }
  }

  if (wantDso) {
    for (const o of cat.dso) {
      if (SKIP.has(o.type) || PARTS.has(o.id)) continue;
      if (filter === 'galaxies' && !GALAXY.has(o.type)) continue;
      if (filter === 'nebulae' && !NEBULA.has(o.type)) continue;
      if (filter === 'clusters' && !CLUSTER.has(o.type)) continue;
      if (filter === 'messier' && !o.m) continue;
      if (filter === 'caldwell' && !o.c) continue;
      if (filter === 'h400' && !o.h400) continue;
      const v = mul3(frame.m, o.vec);
      if (v[2] < -0.05) continue;
      const alt = Math.asin(clamp(v[2], -1, 1)) * R2D, az = wrap360(Math.atan2(v[0], v[1]) * R2D);
      const hz = ctx.horizonFn(az);
      if (alt < Math.max(hz, includeLow ? 0 : 10)) continue;
      const r = dsoItem(o, { alt, az, v }, ctx);
      if (filter === 'easy' && (r.vis < 0.55 || alt < 25 || r.fMoon < 0.6 || interest(o) < 0.55)) continue;
      if (r.score < 1.5 && filter === 'all') continue;
      const key = `dso:${o.id}`;
      const names = dsoCommonNames(o);
      items.push({
        key, kind: 'dso', o, title: dsoTitle(o), name: names[0] || '', typeText: typeWords(o.type),
        mag: o.mag, size: o.maj, alt, az, ra: o.ra, dec: o.dec, score: r.score, moonHurts: r.fMoon < 0.5,
        place: skyPlace(az, alt), low: alt < 20, seen: ctx.seen.has(key),
      });
    }
  }

  items.sort((a, b) => b.score - a.score);
  const out = items.slice(0, limit);
  for (const it of out) {
    if (!it.note) it.note = it.kind === 'dso' ? describeDso(it.o) : it.note;
    if (it.kind !== 'moon' && it.kind !== 'planet') it.best = bestTime(it.ra, it.dec, ctx);
  }
  return out;
}

function findStar(s, desig) {
  for (let i = 0; i < s.n; i++) if (s.desig[i] === desig) return i;
  return null;
}

// Designation -> star index map (built once per catalogue).
export function starDesigMap(s) {
  const m = new Map();
  for (let i = 0; i < s.n; i++) if (s.desig[i] && !m.has(s.desig[i])) m.set(s.desig[i], i);
  return m;
}
