import { test } from 'node:test';
import assert from 'node:assert/strict';
import { lib, loadCatalog } from './helpers.mjs';

const { makeContext, rankTonight, starDesigMap, bestTime } = await lib('tonight.js');
const { horizonTable, normalizeHorizon } = await lib('horizon.js');
const cat = await loadCatalog();
cat.starByDesig = starDesigMap(cat.stars);
const bucharest = { lat: 44.43, lon: 26.1, elev: 80 };

test('a December evening in Bucharest: showpieces first, planets on top', () => {
  const ctx = makeContext({ ms: Date.UTC(2026, 11, 8, 19, 30), site: bucharest });
  const t0 = performance.now();
  const list = rankTonight(cat, ctx, { limit: 40 });
  const dt = performance.now() - t0;
  assert.ok(dt < 400, `ranking took ${dt} ms`);
  const titles = list.map((x) => x.title);
  // Every listed object is up.
  assert.ok(list.every((x) => x.alt > 0));
  // Planets/Moon that are up come first.
  const firstNonSolar = list.findIndex((x) => !x.solar);
  assert.ok(list.slice(firstNonSolar).every((x) => !x.solar), 'solar system first');
  // Classic December showpieces are in the top 40.
  for (const want of ['M31', 'M45', 'Caldwell 14']) assert.ok(titles.includes(want), `${want} in ${titles.join(', ')}`);
  // Faint anonymous galaxies are not.
  assert.ok(list.filter((x) => x.kind === 'dso' && !x.o.m && !x.o.c && !x.o.name && !x.o.h400).length < 8);
  // Rows have the words the UI shows.
  const m31 = list.find((x) => x.title === 'M31');
  assert.match(m31.typeText, /galaxy/);
  assert.ok(m31.note.length > 20);
  assert.ok(m31.best && m31.best.text);
  assert.match(m31.place, /(north|south|east|west|overhead)/);
});

test('filters', () => {
  const ctx = makeContext({ ms: Date.UTC(2026, 11, 8, 20), site: bucharest });
  const gal = rankTonight(cat, ctx, { filter: 'galaxies', limit: 30 });
  assert.ok(gal.length > 10 && gal.every((x) => x.kind === 'dso' && /galax/.test(x.typeText)));
  const mes = rankTonight(cat, ctx, { filter: 'messier', limit: 200 });
  assert.ok(mes.length > 20 && mes.every((x) => x.o.m));
  const dbl = rankTonight(cat, ctx, { filter: 'doubles' });
  assert.ok(dbl.length >= 5 && dbl.every((x) => x.double));
  assert.ok(dbl.some((x) => x.title === 'Almach'), dbl.map((x) => x.title).join(','));
  const h400 = rankTonight(cat, ctx, { filter: 'h400', limit: 400 });
  assert.ok(h400.length > 50 && h400.every((x) => x.o.h400));
  const easy = rankTonight(cat, ctx, { filter: 'easy', limit: 50 });
  assert.ok(easy.length > 5 && easy.every((x) => x.alt >= 12));
});

test('the local horizon hides objects behind it', () => {
  const ms = Date.UTC(2026, 11, 8, 20);
  const open = makeContext({ ms, site: bucharest });
  const all = rankTonight(cat, open, { filter: 'messier', limit: 200 });
  // A wall of trees 60° high everywhere except the north.
  const pts = normalizeHorizon([[0, 5], [45, 60], [315, 60], [180, 60]]);
  const walled = makeContext({ ms, site: bucharest, horizonFn: horizonTable(pts) });
  const some = rankTonight(cat, walled, { filter: 'messier', limit: 200 });
  assert.ok(some.length < all.length);
  for (const x of some) assert.ok(x.alt >= walled.horizonFn(x.az) - 1e-6);
});

test('daytime and moonlight lower faint objects', () => {
  const day = makeContext({ ms: Date.UTC(2026, 11, 8, 11), site: bucharest });
  const night = makeContext({ ms: Date.UTC(2026, 11, 8, 22), site: bucharest });
  const dayGal = rankTonight(cat, day, { filter: 'galaxies', limit: 5 });
  const nightGal = rankTonight(cat, night, { filter: 'galaxies', limit: 5 });
  const best = (l) => (l.length ? l[0].score : 0);
  assert.ok(best(dayGal) < best(nightGal) * 0.5, `${best(dayGal)} vs ${best(nightGal)}`);
});

test('best time words', () => {
  const ctx = makeContext({ ms: Date.UTC(2026, 11, 8, 18), site: bucharest });
  // M42 rises in the evening in December: best around local midnight.
  const b = bestTime(83.82, -5.39, ctx);
  assert.match(b.text, /best around|highest/);
  // An object far south never gets high: stays low.
  assert.equal(bestTime(100, -60, ctx).text, 'stays low tonight');
});
