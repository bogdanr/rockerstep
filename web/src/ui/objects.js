// One object model for the card, lists and actions: deep-sky objects, stars, planets, Moon, Sun.
import { dsoTitle, dsoIds, dsoCommonNames, starObject, findDso } from '../lib/catalog.js';
import { describeDso, describePlanet, describeStar, typeWords, TYPE_HELP, ratingOf, DOUBLES } from '../lib/describe.js';
import { bodyInfo, bodyRaDec, nextRise, nextSet, nextTransitBody } from '../lib/sky.js';
import { makeFrame, frameAltAz, nextTransit, hourAngleAtAlt, transitAlt, DAY_MS } from '../lib/coords.js';
import { CON, conName } from '../lib/names.js';

export function keyOfRef(ref) {
  switch (ref.kind) {
    case 'dso': return `dso:${ref.o.id}`;
    case 'star': return `star:${ref.i}`;
    case 'con': return `con:${ref.con}`;
    case 'moon': return 'moon';
    case 'sun': return 'sun';
    default: return `planet:${ref.body}`;
  }
}

export function resolveKey(cat, key, ms = Date.now(), site = null) {
  if (!key) return null;
  if (key === 'moon' || key === 'sun' || key.startsWith('planet:')) {
    const body = key === 'moon' ? 'Moon' : key === 'sun' ? 'Sun' : key.slice(7);
    const info = site ? bodyInfo(body, ms, site) : null;
    return {
      key, kind: key === 'moon' ? 'moon' : key === 'sun' ? 'sun' : 'planet', body, title: body,
      names: [], typeText: key === 'moon' ? 'our Moon' : key === 'sun' ? 'our star' : 'planet',
      mag: info?.mag, size: info ? info.diam / 60 : null, ra: info?.ra, dec: info?.dec, info,
      note: describePlanet(body, info || {}), moving: true,
    };
  }
  if (!cat) return null;
  if (key.startsWith('dso:')) {
    const o = findDso(cat, key.slice(4));
    if (!o) return null;
    const names = dsoCommonNames(o);
    return {
      key: `dso:${o.id}`, kind: 'dso', o, title: dsoTitle(o), name: names[0] || '', names,
      ids: dsoIds(o, cat.aliasesOf), typeText: typeWords(o.type), typeHelp: TYPE_HELP[o.type] || '',
      mag: o.mag, size: o.maj, sizeMin: o.min, con: o.con, ra: o.ra, dec: o.dec, note: describeDso(o),
      rating: ratingOf(o), sb: o.sb,
    };
  }
  if (key.startsWith('star:') || key.startsWith('hip:')) {
    const s = cat.stars;
    const i = key.startsWith('hip:') ? cat.byHip.get(Number(key.slice(4))) : Number(key.slice(5));
    if (i == null || !(i >= 0 && i < s.n)) return null;
    const so = starObject(s, i);
    const dbl = DOUBLES.find((d) => d[0] === so.desig);
    return {
      ...so, key: `star:${i}`, name: so.title !== so.desig ? so.desig : '', typeText: dbl ? `double star, ${dbl[1]}″ apart` : 'star',
      typeHelp: dbl ? TYPE_HELP['**'] : '', note: describeStar(so), double: !!dbl,
    };
  }
  if (key.startsWith('con:')) {
    const abbr = key.slice(4);
    const label = cat.lines.labels.find((l) => l.con === abbr);
    return {
      key, kind: 'con', con: abbr, title: conName(abbr), names: [CON[abbr]?.gen].filter(Boolean),
      typeText: 'constellation', ra: label?.ra, dec: label?.dec, note: 'A constellation: one of the 88 areas the sky is divided into.',
    };
  }
  return null;
}

// Where it is now: {az, alt, ra, dec} (planets recomputed for `ms`).
export function positionNow(obj, site, ms = Date.now()) {
  if (!obj || !site || obj.ra == null) return null;
  if (obj.body) {
    const info = bodyInfo(obj.body, ms, site);
    return { az: info.az, alt: info.alt, ra: info.ra, dec: info.dec, info };
  }
  const h = frameAltAz(makeFrame(ms, site.lat, site.lon), obj.ra, obj.dec);
  return { az: h.az, alt: h.alt, ra: obj.ra, dec: obj.dec };
}

// Its position as a function of time (for searches over the night): ms -> {az, alt}.
export function positionFn(obj, site) {
  if (!obj || !site || obj.ra == null) return null;
  if (obj.body) {
    return (t) => {
      const r = bodyRaDec(obj.body, t, site);
      return frameAltAz(makeFrame(t, site.lat, site.lon), r.ra, r.dec);
    };
  }
  return (t) => frameAltAz(makeFrame(t, site.lat, site.lon), obj.ra, obj.dec);
}

// Rise, highest point and set within the next day (above `minAlt`, default the horizon).
export function riseTransitSet(obj, site, ms = Date.now(), minAlt = 0) {
  if (!obj || !site || obj.ra == null) return null;
  if (obj.body) {
    try {
      return {
        rise: nextRise(obj.body, ms, site), set: nextSet(obj.body, ms, site),
        transit: nextTransitBody(obj.body, ms - DAY_MS / 2, site),
      };
    } catch (e) {
      return null;
    }
  }
  const transit = nextTransit(obj.ra, obj.dec, ms - DAY_MS / 2, site.lon);
  const h0 = hourAngleAtAlt(obj.dec, site.lat, minAlt);
  const maxAlt = transitAlt(obj.dec, site.lat);
  if (h0 === 'up') return { transit, maxAlt, circumpolar: true };
  if (h0 === 'down') return { maxAlt, never: true };
  const half = (h0 / 15) * 3600000 * 0.99727;
  let rise = transit - half, set = transit + half;
  // Next events after now.
  if (set < ms) {
    rise += 86164091;
    set += 86164091;
  }
  return { rise: rise > ms ? rise : null, transit: transit > ms - 3600000 ? transit : transit + 86164091, set, maxAlt };
}

// Arguments for mount.goto / mount.target.
export function skyArgs(obj, site, ms = Date.now()) {
  if (obj.body) {
    const p = positionNow(obj, site, ms);
    return { ra: p.ra, dec: p.dec, epoch: 'J2000', name: obj.title };
  }
  const a = { ra: obj.ra, dec: obj.dec, epoch: 'J2000', name: obj.kind === 'dso' && obj.name ? `${obj.title} ${obj.name}`.slice(0, 40) : obj.title };
  if (obj.pmra || obj.pmdec) {
    a.pmra = obj.pmra;
    a.pmdec = obj.pmdec;
  }
  return a;
}

