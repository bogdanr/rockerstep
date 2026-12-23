// The telescope as simple line art seen from a fixed camera: ground board, rocker box with its side
// boards and altitude bearings, and the tube. dobScene() returns flat polygons in painter's order (far
// to near) in screen units, for an SVG: faces are filled with the background so nearer ones hide what
// is behind, and the tube only strokes its outline and its visible end.
// Mount frame: x along the altitude axis, y forward, z up (ground board top = 0). The tube tilts in the
// y-z plane: altitude 0 is level, 90 straight up, 180 level the other way (past straight up). `az` turns
// the rocker box clockwise seen from above.
const D2R = Math.PI / 180;
const S = 100; // screen units per model unit
const ZP = 0.46; // altitude axis height
const BACK = 0.24, FRONT = 0.8, TR = 0.15, N = 18, SEG = 3; // tube
const BOX = 0.26, LOW = 0.22, BASE = 0.05, BEAR = 0.11; // rocker box
export const DOB_RING = [0.9, 1.0]; // radii of the range bands (outside the tube)
// Camera: world azimuth and elevation. DOB_AZ is the base angle at which the tube's plane is turned a
// little towards the camera: level points right, straight up points up, 180 points left.
const CAM = [200, 22];
export const DOB_AZ = 128;

function camera() {
  const [th, ph] = CAM;
  const c = [Math.sin(th * D2R) * Math.cos(ph * D2R), Math.cos(th * D2R) * Math.cos(ph * D2R), Math.sin(ph * D2R)];
  const n = Math.hypot(c[0], c[1]);
  const r = [-c[1] / n, c[0] / n, 0]; // up x c: screen right
  const u = [-c[2] * r[1], c[2] * r[0], c[0] * r[1] - c[1] * r[0]]; // c x r: screen up
  return { c, r, u, th };
}

const fmt = (p) => `${p[0].toFixed(1)} ${p[1].toFixed(1)}`;
const pathOf = (pts, close = true) => `M${pts.map(fmt).join('L')}${close ? 'Z' : ''}`;
const depthOf = (pts) => pts.reduce((a, p) => a + p[2], 0) / pts.length;

// Convex hull of screen points (monotone chain).
function hull(pts) {
  const p = pts.slice().sort((a, b) => a[0] - b[0] || a[1] - b[1]);
  const cross = (o, a, b) => (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
  const lo = [], up = [];
  for (const q of p) {
    while (lo.length >= 2 && cross(lo[lo.length - 2], lo[lo.length - 1], q) <= 0) lo.pop();
    lo.push(q);
  }
  for (let i = p.length - 1; i >= 0; i--) {
    const q = p[i];
    while (up.length >= 2 && cross(up[up.length - 2], up[up.length - 1], q) <= 0) up.pop();
    up.push(q);
  }
  return lo.slice(0, -1).concat(up.slice(0, -1));
}

// arcs: [{from, to, cls, r?: [inner, outer], hatch?}] bands around the altitude axis in the tube's plane
// (degrees, like `alt`); `hatch` draws radial strokes instead of a filled band (a no-go zone).
// guides: the horizon and straight-up lines with labels.
export function dobScene({ az = DOB_AZ, alt = 0, arcs = [], guides = false } = {}) {
  const { c, r, u } = camera();
  const ca = Math.cos(az * D2R), sa = Math.sin(az * D2R);
  // Mount frame -> world (rotated by az) -> screen [x, y, depth]; W: world points (ground board).
  const W = (x, y, z) => [S * (x * r[0] + y * r[1]), -S * (x * u[0] + y * u[1] + z * u[2]), x * c[0] + y * c[1] + z * c[2]];
  const P = (x, y, z) => W(x * ca + y * sa, -x * sa + y * ca, z);
  const facing = (x, y, z) => (x * ca + y * sa) * c[0] + (-x * sa + y * ca) * c[1] + z * c[2] > 0;
  const back = [], faces = [];

  // Ground board: its rim and top, always at the back.
  const g0 = [], g1 = [];
  for (let k = 0; k < 32; k++) {
    const t = (2 * Math.PI * k) / 32;
    g0.push(W(0.56 * Math.cos(t), 0.56 * Math.sin(t), -0.05));
    g1.push(W(0.56 * Math.cos(t), 0.56 * Math.sin(t), 0));
  }
  back.push({ cls: 'g', d: pathOf(hull(g0.concat(g1))) }, { cls: 'g', d: pathOf(g1) });

  // Range bands and guides in the tube's plane, behind the telescope (they are wider than it).
  const arcPt = (rad, a) => P(0, rad * Math.cos(a * D2R), ZP + rad * Math.sin(a * D2R));
  for (const a of arcs) {
    if (!(a.to > a.from)) continue;
    const [r0, r1] = a.r || DOB_RING;
    const n = Math.max(2, Math.ceil((a.to - a.from) / 3));
    const at = (k) => a.from + ((a.to - a.from) * k) / n;
    if (a.hatch) {
      let d = '';
      for (let k = 0; k <= n; k++) d += pathOf([arcPt(r0, at(k)), arcPt(r1, at(k))], false);
      back.push({ cls: a.cls, d });
      continue;
    }
    const pts = [];
    for (let k = 0; k <= n; k++) pts.push(arcPt(r1, at(k)));
    for (let k = n; k >= 0; k--) pts.push(arcPt(r0, at(k)));
    back.push({ cls: a.cls, d: pathOf(pts) });
  }
  const texts = [];
  if (guides) {
    const g = 1.08;
    back.push({ cls: 'gl', d: pathOf([arcPt(g, 180), arcPt(g, 0)], false) }, { cls: 'gl', d: pathOf([arcPt(0, 0), arcPt(g, 90)], false) });
    const lab = (a, rad, text, anchor) => {
      const p = arcPt(rad, a);
      texts.push({ x: p[0], y: p[1], text, anchor });
    };
    lab(-1.5, 1.12, '0°', 'start');
    lab(181.5, 1.12, '180°', 'end');
    lab(90, 1.13, '90°', 'middle');
  }

  // Rocker box: base plate, low front and back boards, side boards up to the bearings.
  // Layers, far to near: base plate, far side board, low boards, tube (10..11), near side board. The tube
  // sits between the side boards, so the near one always hides part of it.
  const board = (pts, layer, cls = 'w') => {
    const q = pts.map((p) => P(...p));
    faces.push({ cls, d: pathOf(q), z: layer + depthOf(q) / 10 });
  };
  board([[-BOX, -BOX, BASE], [BOX, -BOX, BASE], [BOX, BOX, BASE], [-BOX, BOX, BASE]], 0);
  for (const y of [BOX, -BOX]) board([[-BOX, y, BASE], [BOX, y, BASE], [BOX, y, LOW], [-BOX, y, LOW]], 4);
  for (const x of [BOX, -BOX]) {
    const layer = facing(x, 0, 0) ? 20 : 2;
    board([[x, -BOX, BASE], [x, BOX, BASE], [x, BOX, LOW], [x, 0.13, ZP - 0.03], [x, -0.13, ZP - 0.03], [x, -BOX, LOW]], layer);
    const b = [];
    for (let k = 0; k < 20; k++) b.push([x + Math.sign(x) * 0.03, BEAR * Math.cos((k * Math.PI) / 10), ZP + BEAR * Math.sin((k * Math.PI) / 10)]);
    board(b, layer + 1, 'b');
  }

  // Tube: rings along the axis; only the side faces turned to the camera are drawn.
  const ct = Math.cos(alt * D2R), st = Math.sin(alt * D2R);
  const at = (s, x, w) => [x, s * ct + w * st, ZP + s * st - w * ct]; // axis position s, ring offsets x, w
  const rings = [];
  for (let i = 0; i <= SEG; i++) {
    const s = -BACK + ((BACK + FRONT) * i) / SEG;
    const ring = [];
    for (let k = 0; k < N; k++) {
      const t = (2 * Math.PI * k) / N;
      ring.push(P(...at(s, TR * Math.cos(t), TR * Math.sin(t))));
    }
    rings.push(ring);
  }
  const vis = [];
  for (let k = 0; k < N; k++) {
    const t = (2 * Math.PI * (k + 0.5)) / N;
    vis.push(facing(Math.cos(t), Math.sin(t) * st, -Math.sin(t) * ct));
  }
  const frontOn = facing(0, ct, st), backOn = !frontOn;
  for (let i = 0; i < SEG; i++) {
    for (let k = 0; k < N; k++) {
      if (!vis[k]) continue;
      const k1 = (k + 1) % N;
      const q = [rings[i][k], rings[i][k1], rings[i + 1][k1], rings[i + 1][k]];
      const e = [];
      if (!vis[(k + N - 1) % N]) e.push(pathOf([q[0], q[3]], false));
      if (!vis[k1]) e.push(pathOf([q[1], q[2]], false));
      if (i === 0 && !backOn) e.push(pathOf([q[0], q[1]], false));
      if (i === SEG - 1 && !frontOn) e.push(pathOf([q[3], q[2]], false));
      faces.push({ cls: 't', d: pathOf(q), e: e.join(''), z: 10 + depthOf(q) / 10 });
    }
  }
  // The end turned to the camera: the open front (with its inner edge) or the closed back.
  const endRing = frontOn ? rings[SEG] : rings[0];
  let e = '';
  if (frontOn) {
    const s = FRONT, inner = [];
    for (let k = 0; k < N; k++) {
      const t = (2 * Math.PI * k) / N;
      inner.push(P(...at(s, 0.8 * TR * Math.cos(t), 0.8 * TR * Math.sin(t))));
    }
    e = pathOf(inner);
  }
  faces.push({ cls: 'tc', d: pathOf(endRing), e, z: 10 + depthOf(endRing) / 10 + 0.001 });

  faces.sort((a, b) => a.z - b.z);
  return { faces: back.concat(faces), texts, box: dobBox(arcs.length > 0 || guides) };
}

// A fixed view box, so the drawing does not jump while it moves.
const boxes = {};
export function dobBox(ring = false) {
  const key = ring ? 1 : 0;
  if (boxes[key]) return boxes[key];
  const { r, u } = camera();
  const W = (x, y, z) => [S * (x * r[0] + y * r[1]), -S * (x * u[0] + y * u[1] + z * u[2])];
  let x0 = Infinity, y0 = Infinity, x1 = -Infinity, y1 = -Infinity;
  const add = (p) => {
    x0 = Math.min(x0, p[0]);
    x1 = Math.max(x1, p[0]);
    y0 = Math.min(y0, p[1]);
    y1 = Math.max(y1, p[1]);
  };
  // Everything the drawing can reach: the ground board, and a sphere around the altitude axis as far as
  // the tube (or the range ring and its labels) go.
  const reach = ring ? 1.2 : FRONT + TR;
  for (let a = 0; a < 360; a += 10) {
    add(W(0.56 * Math.cos(a * D2R), 0.56 * Math.sin(a * D2R), -0.05));
    for (let e = -20; e <= 90; e += 10) {
      const ce = Math.cos(e * D2R);
      add(W(reach * ce * Math.cos(a * D2R), reach * ce * Math.sin(a * D2R), ZP + reach * Math.sin(e * D2R)));
    }
  }
  const m = 6;
  boxes[key] = `${(x0 - m).toFixed(0)} ${(y0 - m).toFixed(0)} ${(x1 - x0 + 2 * m).toFixed(0)} ${(y1 - y0 + 2 * m).toFixed(0)}`;
  return boxes[key];
}
