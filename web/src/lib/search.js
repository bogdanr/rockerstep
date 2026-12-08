// Instant, typo-tolerant search over the catalogue: Messier, NGC/IC (+ aliases), Caldwell, other ids,
// common names, star names and Bayer/Flamsteed designations, planets and constellations.
import { fold, GREEK, GREEK_ABBR, CONSTELLATIONS, DSO_NAMES, STAR_NAMES } from './names.js';
import { dsoTitle, dsoCommonNames, findDso, prettyId, starTitle } from './catalog.js';

const GREEK_NAMES = new Set(Object.values(GREEK));
const compact = (s) => s.replace(/[\s.\-_]+/g, '');

// Constellation lookup by abbreviation, name or genitive (folded).
const CON_LOOKUP = new Map();
for (const [abbr, name, gen] of CONSTELLATIONS) {
  for (const k of [abbr, name, gen]) CON_LOOKUP.set(compact(fold(k)), abbr);
}

// "α¹ Cen" -> {greek:'alpha', num:'1', con:'cen'}; "61 Cyg" -> {flam:'61', con:'cyg'}
function parseDesig(desig) {
  const f = fold(desig); // "alpha 1 cen", "61 cyg"
  const m = f.match(/^([a-z]+)\s*(\d?)\s+([a-z]{3})$/);
  if (m && GREEK_NAMES.has(m[1])) return { greek: m[1], num: m[2] || '', con: m[3] };
  const n = f.match(/^(\d+)\s+([a-z]{3})$/);
  if (n) return { flam: n[1], con: n[2] };
  return null;
}

// Query -> designation key(s), e.g. "alpha lyr", "α Lyr", "alf lyrae", "eps1 lyr", "61 cyg".
function queryDesig(qf) {
  const m = qf.match(/^([a-z]+)\s*(\d?)\s+([a-z ]+)$/);
  if (m) {
    let g = m[1];
    if (GREEK_ABBR[g]) g = GREEK_ABBR[g];
    const con = CON_LOOKUP.get(compact(m[3]));
    if (GREEK_NAMES.has(g) && con) return { greek: g, num: m[2] || '', con: con.toLowerCase() };
  }
  const n = qf.match(/^(\d+)\s+([a-z ]+)$/);
  if (n) {
    const con = CON_LOOKUP.get(compact(n[2]));
    if (con) return { flam: n[1], con: con.toLowerCase() };
  }
  return null;
}

// Damerau-Levenshtein (optimal string alignment) with an early exit above `max`.
export function editDistance(a, b, max = 3) {
  if (Math.abs(a.length - b.length) > max) return max + 1;
  const n = a.length, m = b.length;
  let prev2 = null, prev = new Array(m + 1), cur = new Array(m + 1);
  for (let j = 0; j <= m; j++) prev[j] = j;
  for (let i = 1; i <= n; i++) {
    cur[0] = i;
    let rowMin = i;
    for (let j = 1; j <= m; j++) {
      const cost = a[i - 1] === b[j - 1] ? 0 : 1;
      let v = Math.min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost);
      if (prev2 && i > 1 && j > 1 && a[i - 1] === b[j - 2] && a[i - 2] === b[j - 1]) v = Math.min(v, prev2[j - 2] + 1);
      cur[j] = v;
      if (v < rowMin) rowMin = v;
    }
    if (rowMin > max) return max + 1;
    const t = prev2 || new Array(m + 1);
    prev2 = prev;
    prev = cur;
    cur = t;
  }
  return prev[m];
}

const fuzzyMax = (len) => (len >= 8 ? 2 : len >= 4 ? 1 : 0);

// Build the search index from a catalogue (lib/catalog.js buildCatalog) plus the solar system.
export function buildSearchIndex(cat, { bodies = ['Moon', 'Mercury', 'Venus', 'Mars', 'Jupiter', 'Saturn', 'Uranus', 'Neptune', 'Sun'] } = {}) {
  const names = []; // {text (folded), tokens, ref, pop, base}
  const ids = new Map(); // compact folded id -> ref
  const desig = new Map(); // "alpha1|lyr", "alpha|lyr", "61|cyg" -> [star index]
  const addName = (text, ref, pop, base = 0) => {
    const f = fold(text);
    if (!f) return;
    names.push({ text: f, tokens: f.split(' '), ref, pop, base });
  };

  for (const b of bodies) {
    const ref = { kind: b === 'Moon' ? 'moon' : b === 'Sun' ? 'sun' : 'planet', body: b };
    addName(b, ref, b === 'Sun' ? 0.5 : 1.2);
  }
  addName('Luna', { kind: 'moon', body: 'Moon' }, 1.0);

  for (const [abbr, name, gen] of CONSTELLATIONS) {
    const ref = { kind: 'con', con: abbr };
    addName(name, ref, 0.3, -120);
    addName(gen, ref, 0.2, -140);
  }

  for (const o of cat.dso) {
    const ref = { kind: 'dso', o };
    ids.set(compact(fold(o.id)), ref);
    if (o.m) ids.set(`m${o.m}`, ref);
    if (o.c) ids.set(`c${o.c}`, ref);
    const pop = o.m ? 1 : o.c ? 0.85 : o.name ? 0.75 : o.h400 ? 0.6 : 0.3 - Math.min(o.mag ?? 15, 16) / 60;
    for (const n of dsoCommonNames(o)) addName(n, ref, pop);
  }
  for (const [from, to] of Object.entries(cat.alias)) {
    const o = cat.byId.get(to);
    if (o) ids.set(compact(fold(from)), { kind: 'dso', o, via: from });
  }
  // Extra names whose key is an alias id (e.g. "NGC 2244").
  for (const key of Object.keys(DSO_NAMES)) {
    if (/^M \d+$/.test(key) || cat.byId.has(key)) continue;
    const o = findDso(cat, key);
    if (o) for (const n of DSO_NAMES[key]) addName(n, { kind: 'dso', o }, o.m ? 1 : 0.75);
  }

  const s = cat.stars;
  for (let i = 0; i < s.n; i++) {
    const ref = { kind: 'star', i };
    const mag = s.mag[i];
    if (s.name[i]) addName(s.name[i], ref, 0.95 - mag / 25);
    for (const extra of STAR_NAMES[s.desig[i]] || []) addName(extra, ref, 0.9 - mag / 25);
    if (s.hip[i]) ids.set(`hip${s.hip[i]}`, ref);
    const d = s.desig[i] && parseDesig(s.desig[i]);
    if (d) {
      const keys = d.greek ? [`${d.greek}${d.num}|${d.con}`, `${d.greek}|${d.con}`] : [`${d.flam}|${d.con}`];
      for (const k of keys) {
        if (!desig.has(k)) desig.set(k, []);
        desig.get(k).push(i);
      }
    }
  }
  return { cat, names, ids, desig };
}

function refKey(ref) {
  switch (ref.kind) {
    case 'dso': return `dso:${ref.o.id}`;
    case 'star': return `star:${ref.i}`;
    case 'con': return `con:${ref.con}`;
    default: return `${ref.kind}:${ref.body}`;
  }
}

function popOf(index, ref) {
  if (ref.kind === 'star') {
    const s = index.cat.stars;
    return (s.name[ref.i] ? 0.95 : 0.5) - s.mag[ref.i] / 25;
  }
  if (ref.kind === 'dso') {
    const o = ref.o;
    return o.m ? 1 : o.c ? 0.85 : o.name ? 0.75 : o.h400 ? 0.6 : 0.3 - Math.min(o.mag ?? 15, 16) / 60;
  }
  if (ref.kind === 'con') return 0.3;
  return 1;
}

// Search. Returns [{ref, score, match}] best first; `match` says what matched (for display).
export function search(index, query, { limit = 40 } = {}) {
  const qf = fold(query);
  if (!qf) return [];
  const qc = compact(qf);
  const results = new Map();
  const add = (ref, score, match) => {
    const k = refKey(ref);
    const prev = results.get(k);
    const total = score + 100 * popOf(index, ref);
    if (!prev || prev.score < total) results.set(k, { ref, score: total, match: match || prev?.match });
  };

  // 1. Catalogue numbers.
  let m;
  if ((m = qc.match(/^(?:m|messier)(\d{1,3})$/))) {
    const n = Number(m[1]);
    const o = index.cat.byMessier.get(n);
    if (o) add({ kind: 'dso', o }, 2000, `M${n}`);
    for (const [k, oo] of index.cat.byMessier) if (k !== n && String(k).startsWith(m[1])) add({ kind: 'dso', o: oo }, 1200 - k / 10);
  }
  if ((m = qc.match(/^(?:c|caldwell|cald)(\d{1,3})$/))) {
    const n = Number(m[1]);
    const o = index.cat.byCaldwell.get(n);
    if (o) add({ kind: 'dso', o }, 1900, `Caldwell ${n}`);
  }
  if ((m = qc.match(/^(ngc|n|ic|i)(\d{1,4})([a-z]?)$/))) {
    const cat = m[1].startsWith('i') ? 'ic' : 'ngc';
    const key = `${cat}${m[2]}${m[3]}`;
    const ref = index.ids.get(key);
    if (ref) add(ref.via ? { kind: 'dso', o: ref.o, via: ref.via } : ref, 2000, ref.via || ref.o.id);
    // A few numeric continuations (ngc70 -> NGC 700..709): useful while typing.
    if (!m[3] && m[2].length <= 3) {
      for (let d = 0; d <= 9; d++) {
        const r2 = index.ids.get(`${cat}${m[2]}${d}`);
        if (r2) add(r2.via ? { kind: 'dso', o: r2.o, via: r2.via } : r2, 1100 - d);
      }
    }
  }
  if ((m = qc.match(/^hip(\d+)$/))) {
    const ref = index.ids.get(`hip${m[1]}`);
    if (ref) add(ref, 2000, `HIP ${m[1]}`);
  }
  {
    const ref = index.ids.get(qc);
    if (ref) add(ref.via ? { kind: 'dso', o: ref.o, via: ref.via } : ref, 1950, ref.via || (ref.o ? ref.o.id : undefined));
  }

  // 2. Bayer / Flamsteed designations.
  const d = queryDesig(qf);
  if (d) {
    const keys = d.greek ? [`${d.greek}${d.num}|${d.con}`] : [`${d.flam}|${d.con}`];
    for (const k of keys)
      for (const i of index.desig.get(k) || []) add({ kind: 'star', i }, 1900, index.cat.stars.desig[i]);
  }

  // 3. Names.
  const qTokens = qf.split(' ');
  const fmax = fuzzyMax(qf.length);
  for (const e of index.names) {
    let score = -1;
    if (e.text === qf) score = 1000;
    else if (e.text.startsWith(qf)) score = 900 - 2 * Math.min(e.text.length - qf.length, 30);
    else if (qTokens.every((t) => e.tokens.some((et) => et.startsWith(t)))) score = 800 - 2 * Math.min(e.text.length - qf.length, 30);
    else if (qf.length >= 3 && e.text.includes(qf)) score = 600;
    else if (fmax > 0) {
      // Whole-name or per-token typo tolerance.
      const dWhole = editDistance(qf, e.text.slice(0, qf.length + 1), fmax);
      const dExact = editDistance(qf, e.text, fmax);
      let dTok = 0;
      for (const t of qTokens) {
        const tm = fuzzyMax(t.length);
        let best = 9;
        for (const et of e.tokens) {
          const dd = t.length >= 4 && et.length > t.length ? Math.min(editDistance(t, et, tm), editDistance(t, et.slice(0, t.length), tm)) : editDistance(t, et, tm);
          if (dd < best) best = dd;
        }
        dTok += best <= tm ? best : 99;
      }
      const dist = Math.min(dExact, dWhole + 0.5, dTok);
      if (dist <= fmax) score = 500 - 100 * dist;
    }
    if (score >= 0) add(e.ref, score + e.base);
  }

  return [...results.values()].sort((a, b) => b.score - a.score).slice(0, limit);
}

// Short display strings for a search result reference.
export function describeRef(index, ref) {
  if (ref.kind === 'dso') {
    const o = ref.o;
    const names = dsoCommonNames(o);
    const ids = [];
    if (o.m) ids.push(o.id === `M ${o.m}` ? null : prettyId(o.id));
    if (ref.via) ids.push(`also ${ref.via}`);
    return { title: dsoTitle(o), name: names[0] || '', extra: ids.filter(Boolean).join(' · ') };
  }
  if (ref.kind === 'star') {
    const s = index.cat.stars;
    const title = starTitle(s, ref.i);
    return { title, name: title !== s.desig[ref.i] ? s.desig[ref.i] : '', extra: (STAR_NAMES[s.desig[ref.i]] || [])[0] || '' };
  }
  if (ref.kind === 'con') {
    const c = CONSTELLATIONS.find((x) => x[0] === ref.con);
    return { title: c ? c[1] : ref.con, name: 'constellation', extra: '' };
  }
  return { title: ref.body, name: '', extra: '' };
}
