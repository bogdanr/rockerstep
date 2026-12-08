// Sky chart geometry: the ground fill and label placement.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { lib, rng } from './helpers.mjs';

const { makeProjector, groundShape } = await lib('projection.js');
const { azAltOf } = await lib('vec.js');
const { horizonTable, normalizeHorizon, nextAbove } = await lib('horizon.js');
const { placeLabels } = await lib('labels.js');

// Winding number of a closed polygon around (x, y).
function winding(poly, x, y) {
  let wn = 0;
  for (let i = 0; i < poly.length; i++) {
    const [x0, y0] = poly[i], [x1, y1] = poly[(i + 1) % poly.length];
    const side = (x1 - x0) * (y - y0) - (x - x0) * (y1 - y0);
    if (y0 <= y) {
      if (y1 > y && side > 0) wn++;
    } else if (y1 <= y && side < 0) wn--;
  }
  return wn;
}
// Is a screen point inside the fill described by groundShape()?
function filled(shape, x, y) {
  if (shape.all) return true;
  if (shape.invert) return shape.loops.reduce((n, l) => n + Math.abs(winding(l, x, y)), 0) % 2 === 0;
  return shape.loops.reduce((n, l) => n + winding(l, x, y), 0) !== 0;
}

test('ground fill covers exactly what is below the horizon, for any view', () => {
  const r = rng(7);
  const trees = normalizeHorizon([[20, 4], [60, 12], [100, 3], [170, 0], [200, 8], [260, 15], [300, 2], [340, 6]]);
  const profiles = [() => 0, (az) => Math.max(0, horizonTable(trees, 0)(az))];
  let checked = 0, wrong = 0;
  for (let trial = 0; trial < 400; trial++) {
    const desk = r() < 0.5;
    const view = {
      az: r.uniform(0, 360), alt: r() < 0.15 ? 0 : r() < 0.2 ? 90 : r.uniform(-20, 90),
      fov: Math.exp(r.uniform(Math.log(1), Math.log(220))), w: desk ? 1280 : 412, h: desk ? 800 : 760,
    };
    const H = profiles[trial % 2];
    const p = makeProjector(view);
    const shape = groundShape(p, H);
    const tol = Math.max(0.03, 2.5 / p.pxPerDeg); // ignore pixels right on the horizon line
    for (let k = 0; k < 60; k++) {
      const x = r.uniform(0, view.w), y = r.uniform(0, view.h);
      const h = azAltOf(p.unproject(x, y));
      const d = h.alt - H(h.az);
      if (Math.abs(d) < tol) continue;
      checked++;
      if (filled(shape, x, y) !== d < 0) wrong++;
    }
  }
  assert.ok(checked > 15000, `checked ${checked}`);
  assert.equal(wrong, 0, `${wrong} of ${checked} pixels on the wrong side`);
});

test('labels: higher priority wins, constellation names move aside or give way', () => {
  const measure = (t) => t.length * 7;
  const placed = placeLabels([
    { text: 'ARIES', x: 100, y: 100, prio: 0, align: 'center', alts: [[0, 0], [0, -14], [0, 14]], strict: true },
    { text: 'M45 Pleiades', x: 80, y: 100, prio: 60 },
    { text: 'CASSIOPEIA', x: 300, y: 50, prio: 0, align: 'center', alts: [[0, 0]], strict: true },
    { text: 'M103', x: 290, y: 50, prio: 60 },
    { obstacle: true, box: [0, 180, 40, 200] },
    { text: 'Jupiter', x: 10, y: 190, prio: 100, alts: [[0, 0], [0, 20]] },
    // A neighbour's symbol (soft): the label takes the free side; a strict label never covers it.
    { obstacle: true, soft: true, box: [330, 290, 350, 310] },
    { text: 'M82', x: 320, y: 300, prio: 55, alts: [[8, 0, 'left'], [-8, 0, 'right']] },
    { text: 'URSA MAJOR', x: 340, y: 300, prio: 0, align: 'center', strict: true },
    { obstacle: true, soft: true, box: [100, 390, 300, 410] },
    { text: 'M110', x: 200, y: 400, prio: 50, alts: [[8, 0, 'left'], [-8, 0, 'right']] },
  ], measure);
  const by = Object.fromEntries(placed.map((l) => [l.text, l]));
  assert.ok(by['M45 Pleiades'] && by.M103, 'object labels are kept');
  assert.equal(by.ARIES.y, 86, 'ARIES moved up out of the way');
  assert.equal(by.CASSIOPEIA, undefined, 'CASSIOPEIA left out (no free spot)');
  assert.equal(by.Jupiter.y, 210, 'Jupiter moved below the obstacle');
  assert.equal(by.M82.align, 'right', 'M82 label on the side away from the neighbouring symbol');
  assert.equal(by['URSA MAJOR'], undefined, 'constellation name does not cover a symbol');
  assert.equal(by.M110?.align, 'left', 'inside a big symbol: still labelled (first free position)');
  for (const a of placed) {
    for (const b of placed) {
      if (a === b) continue;
      const o = a.box[0] < b.box[2] && a.box[2] > b.box[0] && a.box[1] < b.box[3] && a.box[3] > b.box[1];
      assert.ok(!o, `${a.text} overlaps ${b.text}`);
    }
  }
});

test('nextAbove finds when an object clears the horizon (or that it never does)', () => {
  // A point circling at constant speed: altitude = 10 sin(2 pi t / day).
  const DAY = 86400000;
  const pos = (t) => ({ az: (t / DAY) * 360, alt: 10 * Math.sin((2 * Math.PI * t) / DAY) });
  assert.equal(nextAbove(pos, () => 0, 0.25 * DAY), 0.25 * DAY, 'already up');
  const t = nextAbove(pos, () => 0, 0.6 * DAY);
  assert.ok(Math.abs(t - DAY) < 30000, `rises at the next day boundary, got ${(t / DAY).toFixed(4)} d`);
  const t5 = nextAbove(pos, () => 5, 0.6 * DAY);
  assert.ok(Math.abs(t5 - (DAY + DAY / 12)) < 30000, 'clears a 5° horizon later (30° of the circle)');
  assert.equal(nextAbove(pos, () => 11, 0.6 * DAY), null, 'never clears an 11° horizon');
});
