import { test } from 'node:test';
import assert from 'node:assert/strict';
import { lib, loadCatalog } from './helpers.mjs';

const { buildSearchIndex, search, describeRef, editDistance } = await lib('search.js');
const { DSO_NAMES } = await lib('names.js');
const { findDso } = await lib('catalog.js');
const cat = await loadCatalog();
const index = buildSearchIndex(cat);

const top = (q, n = 1) => search(index, q).slice(0, n).map((r) => describeRef(index, r.ref).title);
const first = (q) => search(index, q)[0]?.ref;

test('Messier in all spellings', () => {
  for (const q of ['m13', 'M13', 'm 13', 'M-13', 'messier 13', 'Messier13']) assert.equal(top(q)[0], 'M13', q);
  assert.equal(first('m13').o.id, 'NGC 6205');
  // While typing "m1", M1 first, then M10..M19.
  const r = top('m1', 5);
  assert.equal(r[0], 'M1');
  assert.ok(r.slice(1).every((t) => /^M1\d$/.test(t)), r.join(','));
});

test('NGC / IC with and without spaces, aliases', () => {
  assert.equal(first('ngc7000').o.id, 'NGC 7000');
  assert.equal(first('NGC 7000').o.id, 'NGC 7000');
  assert.equal(first('IC 434').o.id, 'IC 434');
  assert.equal(first('ic434').o.id, 'IC 434');
  // NGC 2244 is folded into NGC 2239 in OpenNGC.
  const r = first('ngc 2244');
  assert.equal(r.o.id, 'NGC 2239');
  assert.equal(r.via, 'NGC 2244');
  assert.match(describeRef(index, r).extra, /NGC 2244/);
});

test('Caldwell numbers', () => {
  assert.equal(first('C 14').o.id, 'C 14'); // Double Cluster
  assert.equal(first('caldwell 20').o.id, 'NGC 7000');
  assert.equal(first('c20').o.id, 'NGC 7000');
});

test('common names', () => {
  assert.equal(top('ring')[0], 'M57');
  assert.equal(top('Ring Nebula')[0], 'M57');
  assert.equal(top('andromeda')[0], 'M31');
  assert.ok(search(index, 'andromeda').some((r) => r.ref.kind === 'con' && r.ref.con === 'And'), 'constellation also listed');
  assert.equal(top('pleiades')[0], 'M45');
  assert.equal(top('orion nebula')[0], 'M42');
  assert.equal(top('orion')[0], 'M42');
  assert.equal(top('whirlpool')[0], 'M51');
  assert.equal(top('double cluster')[0], 'Caldwell 14');
  assert.equal(top('beehive')[0], 'M44');
  assert.equal(top("cat's eye")[0], 'NGC 6543');
  assert.equal(top('veil')[0].startsWith('NGC 69'), true);
});

test('typos', () => {
  assert.equal(top('andromda')[0], 'M31');
  assert.equal(top('plejades')[0], 'M45');
  assert.equal(top('whirpool')[0], 'M51');
  assert.equal(top('betelguese')[0], 'Betelgeuse');
  assert.equal(top('arcturs')[0], 'Arcturus');
  assert.equal(top('saturm')[0], 'Saturn');
});

test('stars by name and designation', () => {
  assert.equal(top('vega')[0], 'Vega');
  for (const q of ['alpha lyr', 'α Lyr', 'alpha lyrae', 'alf lyr', 'Alpha Lyrae']) assert.equal(top(q)[0], 'Vega', q);
  assert.equal(top('61 cyg')[0], '61 Cyg');
  assert.equal(top('beta cyg')[0], 'Albireo');
  assert.equal(top('albireo')[0], 'Albireo');
  assert.equal(top('polaris')[0], 'Polaris');
  assert.equal(top('north star')[0], 'Polaris');
  assert.match(top('eps lyr')[0], /^ε[¹²] Lyr$/);
  assert.equal(top('double double')[0], 'ε¹ Lyr');
  assert.equal(top('mizar')[0], 'Mizar');
  assert.equal(top('hip 91262')[0], 'Vega');
});

test('planets, Moon and constellations', () => {
  assert.equal(first('jupiter').body, 'Jupiter');
  assert.equal(first('moon').kind, 'moon');
  assert.equal(first('cygnus').kind, 'con');
  assert.equal(first('ursa major').con, 'UMa');
});

test('every extra common name points at a catalogue object', () => {
  const missing = Object.keys(DSO_NAMES).filter((k) => !/^M \d+$/.test(k) && !findDso(cat, k));
  assert.deepEqual(missing, []);
});

test('search is fast', () => {
  const t0 = performance.now();
  for (const q of ['m13', 'ring', 'andromda', 'ngc 2244', 'alpha lyr', 'whirpool', 'x']) search(index, q);
  const dt = performance.now() - t0;
  assert.ok(dt < 150, `${dt} ms for 7 queries`);
});

test('edit distance', () => {
  assert.equal(editDistance('kitten', 'sitting'), 3);
  assert.equal(editDistance('betelguese', 'betelgeuse'), 1); // transposition
  assert.equal(editDistance('abc', 'abc'), 0);
});
