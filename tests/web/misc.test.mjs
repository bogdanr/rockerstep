// Radar maths, chart projection, local horizon, calibration star choice, descriptions, cities.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { lib, loadCatalog } from './helpers.mjs';

const { radarModel, radarRadius, radarRings } = await lib('radar.js');
const { makeProjector, panView, zoomView, clipRuns } = await lib('projection.js');
const { vecAzAlt, azAltOf, sepAzAlt, dot } = await lib('vec.js');
const { horizonAlt, normalizeHorizon, horizonTable } = await lib('horizon.js');
const { pickCalibrationStars, coverage } = await lib('calib.js');
const { describeDso, describePlanet, DOUBLES } = await lib('describe.js');
const { CITIES, nearestCity } = await lib('cities.js');
const cat = await loadCatalog();

test('radar: log scale, field ring, words', () => {
  const field = 0.43;
  assert.equal(radarRadius(0, field), 0);
  assert.ok(Math.abs(radarRadius(field, field) - 0.2) < 1e-9);
  assert.ok(Math.abs(radarRadius(180, field) - 1) < 1e-9);
  assert.ok(radarRadius(5, field) < radarRadius(20, field));
  const m = radarModel({ dAz: -12, dAlt: 4, dist: 12.5, inField: false, alt: 30 }, field);
  assert.equal(m.h.text, 'Left 12°');
  assert.equal(m.v.text, 'Up 4.0°');
  assert.ok(m.x < 0 && m.y > 0, 'dot to the upper left');
  const near = radarModel({ dAz: 0.05, dAlt: -0.2, dist: 0.21, inField: true, alt: 50 }, field);
  assert.equal(near.inField, true);
  assert.equal(near.h, null); // tiny horizontal component: no instruction
  assert.equal(near.v.text, 'Down 12′');
  assert.ok(radarRings(field).length >= 4);
});

test('projection: centre maps to screen centre, round trip, zenith up', () => {
  const view = { az: 180, alt: 40, fov: 90, w: 400, h: 800 };
  const p = makeProjector(view);
  const c = p.project(vecAzAlt(180, 40));
  assert.ok(Math.abs(c[0] - 200) < 1e-9 && Math.abs(c[1] - 400) < 1e-9);
  const higher = p.project(vecAzAlt(180, 50)).slice();
  assert.ok(higher[1] < 400, 'higher altitude is up on screen');
  const west = p.project(vecAzAlt(200, 40)).slice();
  assert.ok(west[0] > 200, 'facing south, west is to the right');
  for (const [x, y] of [[10, 10], [390, 700], [200, 400]]) {
    const v = p.unproject(x, y);
    const back = p.project(v);
    assert.ok(Math.abs(back[0] - x) < 1e-6 && Math.abs(back[1] - y) < 1e-6);
  }
  // Edge of the width is fov/2 from the centre.
  const edge = azAltOf(p.unproject(400, 400));
  assert.ok(Math.abs(sepAzAlt(edge.az, edge.alt, 180, 40) - 45) < 1e-6);
  // Looking straight up works (no singularity).
  const z = makeProjector({ az: 0, alt: 90, fov: 120, w: 400, h: 400 });
  const pz = z.project(vecAzAlt(0, 90));
  assert.ok(Math.abs(pz[0] - 200) < 1e-9 && Math.abs(pz[1] - 200) < 1e-9);
});

test('pan and zoom keep the view sane', () => {
  let v = { az: 180, alt: 40, fov: 90, w: 400, h: 800 };
  v = { ...v, ...panView(v, 100, 0) };
  assert.ok(v.az < 180, 'dragging right turns left');
  v = { ...v, ...panView(v, 0, 5000) };
  assert.equal(v.alt, 90);
  const z = zoomView({ az: 180, alt: 40, fov: 90, w: 400, h: 800 }, 2, 200, 400);
  assert.ok(Math.abs(z.fov - 45) < 1e-9 && Math.abs(z.az - 180) < 1e-6 && Math.abs(z.alt - 40) < 1e-6);
});

test('clipping a line that goes behind the viewer', () => {
  const c = vecAzAlt(0, 0);
  const pts = [];
  for (let az = -30; az <= 170; az += 2) pts.push(vecAzAlt(az, 0)); // lines are subdivided to a few degrees
  const runs = clipRuns(pts, c, Math.cos((100 * Math.PI) / 180));
  assert.equal(runs.length, 1);
  const last = runs[0][runs[0].length - 1];
  assert.ok(Math.abs(dot(last, c) - Math.cos((100 * Math.PI) / 180)) < 0.02);
});

test('local horizon interpolation wraps at north', () => {
  const pts = normalizeHorizon([[350, 10], [10, 20], [180, 30]]);
  assert.ok(Math.abs(horizonAlt(pts, 0) - 15) < 1e-9);
  assert.ok(Math.abs(horizonAlt(pts, 95) - 25) < 1e-9);
  assert.equal(horizonAlt([], 123, 3), 3);
  const t = horizonTable(pts, 0);
  assert.ok(Math.abs(t(0) - 15) < 1e-6 && Math.abs(t(359.5) - horizonAlt(pts, 359.5)) < 0.01);
});

test('calibration stars cover the sky', () => {
  const site = { lat: 44.43, lon: 26.1 };
  for (const ms of [Date.UTC(2026, 11, 8, 20), Date.UTC(2026, 6, 1, 21)]) {
    const list = pickCalibrationStars(cat, ms, site, { count: 14 });
    assert.ok(list.length >= 12, `${list.length} stars`);
    assert.ok(list.every((s) => s.alt >= 18 && s.alt <= 80));
    const cov = coverage(list);
    assert.ok(cov.octants >= 7 && cov.bands >= 2, JSON.stringify(cov));
    // No two stars very close.
    for (let i = 0; i < list.length; i++)
      for (let j = i + 1; j < list.length; j++) assert.ok(sepAzAlt(list[i].az, list[i].alt, list[j].az, list[j].alt) > 10);
  }
});

test('descriptions read well', () => {
  const m13 = cat.byMessier.get(13);
  assert.match(describeDso(m13), /Hercules/);
  const anon = cat.dso.find((o) => o.type === 'G' && o.mag > 14);
  assert.match(describeDso(anon), /faint/i);
  assert.match(describePlanet('Saturn'), /rings/);
  assert.match(describePlanet('Sun'), /Never/);
  // Every double star exists in the star catalogue.
  const desigs = new Set(cat.stars.desig);
  assert.deepEqual(DOUBLES.filter((d) => !desigs.has(d[0])).map((d) => d[0]), []);
});

test('cities: about 150, including Romanian towns, nearest lookup', () => {
  assert.ok(CITIES.length >= 140 && CITIES.length <= 210, `${CITIES.length}`);
  assert.ok(CITIES.filter((c) => c[1] === 'Romania').length >= 40);
  assert.equal(nearestCity(45.80, 24.15).name, 'Sibiu');
  for (const c of CITIES) assert.ok(Math.abs(c[2]) <= 90 && Math.abs(c[3]) <= 180);
});
