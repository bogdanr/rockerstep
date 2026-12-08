// Catalogue parsing (docs/api.md section 5) into compact, fast structures.
import { vecRaDec, sepVec } from './vec.js';
import { applyProperMotion } from './coords.js';
import { DSO_NAMES, STAR_NAMES, STAR_TITLES, conName } from './names.js';

function fieldIndex(fields) {
  const ix = {};
  fields.forEach((f, i) => (ix[f] = i));
  return ix;
}

// Stars: column arrays. Positions are moved to `epochMs` by proper motion (vectors in J2000 frame).
export function parseStars(json, epochMs = Date.now()) {
  const ix = fieldIndex(json.fields);
  const rows = json.rows;
  const n = rows.length;
  const s = {
    n,
    ra: new Float64Array(n), dec: new Float64Array(n), mag: new Float32Array(n), bv: new Float32Array(n),
    pmra: new Float32Array(n), pmdec: new Float32Array(n), hip: new Int32Array(n),
    vec: new Float64Array(n * 3), name: new Array(n), desig: new Array(n), con: new Array(n),
  };
  for (let i = 0; i < n; i++) {
    const r = rows[i];
    const ra = r[ix.ra], dec = r[ix.dec];
    s.ra[i] = ra;
    s.dec[i] = dec;
    s.mag[i] = r[ix.mag];
    s.bv[i] = r[ix.bv] == null ? 0.6 : r[ix.bv];
    s.pmra[i] = r[ix.pmra] || 0;
    s.pmdec[i] = r[ix.pmdec] || 0;
    s.hip[i] = r[ix.hip] || 0;
    s.name[i] = r[ix.name] || '';
    s.desig[i] = r[ix.desig] || '';
    s.con[i] = r[ix.con] || '';
    const p = applyProperMotion(ra, dec, s.pmra[i], s.pmdec[i], epochMs);
    const v = vecRaDec(p.ra, p.dec);
    s.vec[i * 3] = v[0];
    s.vec[i * 3 + 1] = v[1];
    s.vec[i * 3 + 2] = v[2];
  }
  return s;
}

export const starVec = (s, i) => [s.vec[i * 3], s.vec[i * 3 + 1], s.vec[i * 3 + 2]];

// Display name of a star: IAU name, a well-known name, or the designation.
export function starTitle(s, i) {
  return s.name[i] || STAR_TITLES[s.desig[i]] || s.desig[i] || (s.hip[i] ? `HIP ${s.hip[i]}` : `Star ${i}`);
}

// Plain-object view of one star.
export function starObject(s, i) {
  const desig = s.desig[i];
  const title = starTitle(s, i);
  return {
    key: s.hip[i] ? `hip:${s.hip[i]}` : `star:${i}`,
    kind: 'star', index: i, title,
    subtitle: [title !== desig ? desig : '', conName(s.con[i])].filter(Boolean).join(' · '),
    names: [s.name[i], STAR_TITLES[desig], desig, ...(STAR_NAMES[desig] || [])].filter(Boolean),
    ra: s.ra[i], dec: s.dec[i], pmra: s.pmra[i], pmdec: s.pmdec[i],
    mag: s.mag[i], bv: s.bv[i], hip: s.hip[i], con: s.con[i], desig,
  };
}

// Deep-sky objects as plain objects.
export function parseDso(json) {
  const ix = fieldIndex(json.fields);
  return json.rows.map((r, i) => {
    const o = {
      i, kind: 'dso', id: r[ix.id], m: r[ix.m] || 0, c: r[ix.c] || 0, type: r[ix.type],
      ra: r[ix.ra], dec: r[ix.dec], mag: r[ix.mag], maj: r[ix.maj], min: r[ix.min], pa: r[ix.pa],
      con: r[ix.con] || '', name: r[ix.name] || '', h400: !!r[ix.h400], sb: r[ix.sb],
    };
    o.vec = vecRaDec(o.ra, o.dec);
    return o;
  });
}

// Alias map {"NGC 2244": "NGC 2239"}; accepts the bare map or {alias:{...}}.
export function parseAlias(json) {
  if (!json) return {};
  if (json.alias && typeof json.alias === 'object') return json.alias;
  const out = {};
  for (const [k, v] of Object.entries(json)) if (typeof v === 'string') out[k] = v;
  return out;
}

// "C 14" -> "Caldwell 14", "NGC 224" stays.
export const prettyId = (id) => (/^C \d+$/.test(id) ? `Caldwell ${id.slice(2)}` : id);

export function dsoTitle(o) {
  return o.m ? `M${o.m}` : prettyId(o.id);
}

// All designations of an object, for display ("M13 · NGC 6205").
export function dsoIds(o, aliasesOf) {
  const ids = [];
  if (o.m) ids.push(`M${o.m}`);
  if (!/^C \d+$/.test(o.id)) ids.push(o.id);
  if (o.c) ids.push(`Caldwell ${o.c}`);
  if (aliasesOf) for (const a of aliasesOf.get(o.id) || []) if (!/^C \d+$/.test(a)) ids.push(a);
  return ids;
}

export function dsoCommonNames(o) {
  // Curated English names first (e.g. "Wild Duck Cluster" rather than "Amas de l'Ecu de Sobieski").
  const names = [];
  for (const n of DSO_NAMES[o.m ? `M ${o.m}` : ''] || []) if (!names.includes(n)) names.push(n);
  for (const n of DSO_NAMES[o.id] || []) if (!names.includes(n)) names.push(n);
  if (o.name) {
    const n = o.name.replace(/^the /, '');
    if (!names.includes(n)) names.push(n);
  }
  return names;
}

// Constellation lines: polylines of J2000 unit vectors, subdivided so that no piece is longer than
// `maxDeg` (straight chart segments then follow the sphere closely). Labels with vectors.
export function parseLines(json, maxDeg = 3) {
  const lines = [];
  for (const c of json.lines || []) {
    for (const pl of c.pts) {
      const out = [];
      for (let k = 0; k < pl.length; k++) {
        const v = vecRaDec(pl[k][0], pl[k][1]);
        if (k > 0) {
          const prev = out[out.length - 1];
          const d = sepVec(prev, v);
          const steps = Math.ceil(d / maxDeg);
          for (let s = 1; s < steps; s++) {
            const f = s / steps;
            const w = Math.sin(((1 - f) * d * Math.PI) / 180), u = Math.sin((f * d * Math.PI) / 180), q = Math.sin((d * Math.PI) / 180);
            out.push([(prev[0] * w + v[0] * u) / q, (prev[1] * w + v[1] * u) / q, (prev[2] * w + v[2] * u) / q]);
          }
        }
        out.push(v);
      }
      lines.push({ con: c.con, pts: out });
    }
  }
  const labels = (json.labels || []).map((l) => ({ con: l.con, name: l.name, ra: l.ra, dec: l.dec, vec: vecRaDec(l.ra, l.dec) }));
  return { lines, labels };
}

// Everything the app needs, built once after the files arrive.
export function buildCatalog({ stars, dso, alias, lines }, epochMs = Date.now()) {
  const s = parseStars(stars, epochMs);
  const d = parseDso(dso);
  const a = parseAlias(alias);
  const byId = new Map();
  const byMessier = new Map(), byCaldwell = new Map();
  for (const o of d) {
    byId.set(o.id, o);
    if (o.m) byMessier.set(o.m, o);
    if (o.c) byCaldwell.set(o.c, o);
  }
  const aliasesOf = new Map();
  for (const [from, to] of Object.entries(a)) {
    if (!aliasesOf.has(to)) aliasesOf.set(to, []);
    aliasesOf.get(to).push(from);
  }
  const byHip = new Map();
  for (let i = 0; i < s.n; i++) if (s.hip[i] && !byHip.has(s.hip[i])) byHip.set(s.hip[i], i);
  return {
    stars: s, dso: d, alias: a, aliasesOf, byId, byMessier, byCaldwell, byHip,
    lines: lines ? parseLines(lines) : { lines: [], labels: [] },
  };
}

// Look up a DSO by any id ("NGC 2244" follows the alias map).
export function findDso(cat, id) {
  let o = cat.byId.get(id);
  if (!o && cat.alias[id]) o = cat.byId.get(cat.alias[id]);
  return o || null;
}
