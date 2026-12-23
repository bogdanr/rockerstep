// The picture at the top of the page: tonight's bright stars on a dome around the telescope drawing of
// the setup wizard (lib/dob.js), all through the same fixed camera. So a tube that is aimed at a star's
// azimuth and altitude also points at it on the screen. Time runs 60 times faster than real.
import { dobScene } from './lib/dob.js';

const D = Math.PI / 180;
const canvas = document.getElementById('sky'), hero = canvas.parentElement, ctx = canvas.getContext('2d');
const still = matchMedia('(prefers-reduced-motion: reduce)');

// Camera of lib/dob.js. The world is turned by half a circle, so it looks towards the south.
const TH = 200 * D, PH = 22 * D, TURN = 180;
const C = [Math.sin(TH) * Math.cos(PH), Math.cos(TH) * Math.cos(PH), Math.sin(PH)];
const n = Math.hypot(C[0], C[1]), RX = [-C[1] / n, C[0] / n];
const UP = [-C[2] * RX[1], C[2] * RX[0], C[0] * RX[1] - C[1] * RX[0]];
const PIVOT = 0.46; // height of the altitude axis in the drawing
function project(az, alt) {
  const a = (az + TURN) * D, h = alt * D, c = Math.cos(h);
  const x = c * Math.sin(a), y = c * Math.cos(a), z = Math.sin(h);
  return [x * RX[0] + y * RX[1], -(x * UP[0] + y * UP[1] + z * UP[2]), x * C[0] + y * C[1] + z * C[2]];
}

// Place and time: the visitor's clock gives the longitude.
const now = new Date(), y = now.getFullYear();
const tz = -Math.max(new Date(y, 0, 1).getTimezoneOffset(), new Date(y, 6, 1).getTimezoneOffset());
const LON = tz / 4, LAT = 45, SPEED = 60;
const dusk = new Date(now).setHours(21, 0, 0, 0);
let night = 0; // ms since dusk: starts when most of the brightest stars are in view
const lst = (t) => (280.46061837 + 360.98564736629 * (t / 86400000 - 10957.5) + LON) % 360;
const sl = Math.sin(LAT * D), cl = Math.cos(LAT * D);
function azAlt(ra, dec, sidereal) {
  const H = (sidereal - ra) * D, d = dec * D;
  const sd = Math.sin(d), cd = Math.cos(d);
  const alt = Math.asin(sd * sl + cd * cl * Math.cos(H));
  const az = Math.atan2(-cd * Math.sin(H), sd * cl - cd * sl * Math.cos(H));
  return [((az / D) + 360) % 360, alt / D];
}

let sky = null, target = null, hover = null, following = false;
const tube = { az: 150, alt: 12, va: 0, vh: 0 };
let W = 0, H = 0, cx = 0, cy = 0, R = 0, k = 1;

function layout() {
  const dpr = Math.min(2, devicePixelRatio || 1);
  W = canvas.clientWidth;
  H = canvas.clientHeight;
  canvas.width = W * dpr;
  canvas.height = H * dpr;
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  const wide = W >= 900;
  cx = wide ? W * 0.67 : W * 0.5;
  cy = H * (wide ? 0.81 : 0.8);
  R = wide ? Math.min(H * 0.72, W * 0.56) : Math.min(H * 0.75, W * 0.98);
  k = (R * (wide ? 0.29 : 0.33)) / 100;
}

const tint = (bv) => (bv < 0 ? '#bcd0ff' : bv < 0.35 ? '#e6ecff' : bv < 0.8 ? '#fff6e6' : bv < 1.25 ? '#ffdcae' : '#ffbf8a');
const fade = (depth, alt) => Math.max(0, Math.min(1, (0.18 - depth) / 0.4)) * Math.max(0, Math.min(1, alt / 7));

function place(s) {
  const [az, alt] = azAlt(s.ra, s.dec, sidereal);
  const p = project(az, alt);
  s.az = az;
  s.alt = alt;
  s.x = cx + p[0] * R;
  s.y = cy + p[1] * R;
  s.a = fade(p[2], alt);
}

let sidereal = 0;
const usable = (s) => s.a > 0.55 && s.alt > 14 && s.alt < 78 && s.x > (W >= 900 ? W * 0.42 : 14) && s.x < W - 14;

function choose(s) {
  if (!s || s === target) return;
  target = s;
  following = false;
  if (still.matches) Object.assign(tube, { az: s.az, alt: s.alt, va: 0, vh: 0 });
  tell();
  if (still.matches) draw();
}

// ---------- readout and buttons
const out = document.getElementById('readout'), picks = document.getElementById('picks');
let told = '';
function tell() {
  if (!target) return;
  const t = new Date(dusk + night);
  const clock = `${String(t.getHours()).padStart(2, '0')}:${String(t.getMinutes()).padStart(2, '0')}`;
  const text = following ? `Following ${target.name}` : `Going to ${target.name}`;
  const nums = `${clock}, azimuth ${Math.round(tube.az) % 360}°, altitude ${Math.round(tube.alt)}°`;
  if (text !== told) {
    told = text;
    out.firstElementChild.textContent = text;
    for (const b of picks.children) b.setAttribute('aria-pressed', String(b.star === target));
  }
  out.lastElementChild.textContent = nums;
}
function offer() {
  const list = sky.named.filter(usable).sort((a, b) => a.rank - b.rank).slice(0, 4);
  if (target && !list.includes(target)) list[list.length < 4 ? list.length : 3] = target;
  if (list.length === picks.children.length && list.every((s) => [...picks.children].some((b) => b.star === s))) return;
  picks.replaceChildren(...list.map((s) => {
    const b = document.createElement('button');
    b.type = 'button';
    b.textContent = s.name;
    b.star = s;
    b.setAttribute('aria-pressed', String(s === target));
    b.onclick = () => choose(s);
    return b;
  }));
}

// ---------- drawing
function ring() {
  ctx.lineWidth = 1;
  for (let a = 0; a < 360; a += 2) {
    const p = project(a, 0);
    const v = Math.max(0.06, Math.min(1, (0.75 - p[2]) / 1.5));
    const len = a % 10 ? 0.012 : a % 30 ? 0.022 : 0.034;
    ctx.strokeStyle = `rgba(200,200,200,${(0.5 * v).toFixed(3)})`;
    ctx.beginPath();
    ctx.moveTo(cx + p[0] * R, cy + p[1] * R);
    ctx.lineTo(cx + p[0] * R * (1 + len), cy + p[1] * R * (1 + len));
    ctx.stroke();
  }
  ctx.font = '500 13px "Hanken Grotesk", system-ui';
  ctx.textAlign = 'center';
  ctx.textBaseline = 'middle';
  for (const [a, t] of [[90, 'E'], [135, 'SE'], [180, 'S'], [225, 'SW'], [270, 'W']]) {
    const p = project(a, 0);
    ctx.fillStyle = 'rgba(200,200,200,0.75)';
    ctx.fillText(t, cx + p[0] * R * 1.0, cy + p[1] * R + (p[2] < 0 ? 14 : 18));
  }
}

const INK = { g: ['#0c0c0c', '#3a3a3a', 1.2], w: ['#000', '#a3a3a3', 1.4], b: ['#000', '#a3a3a3', 1.4], t: ['#000', '#000', 0.7], tc: ['#000', '#ececec', 1.6] };
function telescope() {
  const s = dobScene({ az: tube.az + TURN, alt: tube.alt });
  ctx.save();
  ctx.translate(cx, cy + PIVOT * 100 * UP[2] * k);
  ctx.scale(k, k);
  ctx.lineJoin = ctx.lineCap = 'round';
  for (const f of s.faces) {
    const [fill, stroke, w] = INK[f.cls];
    const p = new Path2D(f.d);
    ctx.fillStyle = fill;
    ctx.strokeStyle = stroke;
    ctx.lineWidth = w;
    ctx.fill(p);
    ctx.stroke(p);
    if (f.e) {
      ctx.strokeStyle = '#ececec';
      ctx.lineWidth = 1.6;
      ctx.stroke(new Path2D(f.e));
    }
  }
  ctx.restore();
}

function draw() {
  ctx.clearRect(0, 0, W, H);
  sidereal = lst(dusk + night);
  for (const s of sky.stars) place(s);
  if (!target || !usable(target)) {
    const next = sky.named.filter(usable).sort((a, b) => a.rank - b.rank)[0];
    if (next) choose(next);
  }
  ring();
  ctx.lineWidth = 1;
  for (const l of sky.lines) {
    let q = null;
    for (const [ra, dec] of l) {
      const [az, alt] = azAlt(ra, dec, sidereal), p = project(az, alt), a = fade(p[2], alt);
      const m = [cx + p[0] * R, cy + p[1] * R, a];
      if (q && a > 0.02 && q[2] > 0.02) {
        ctx.strokeStyle = `rgba(150,160,185,${(0.42 * Math.min(a, q[2])).toFixed(3)})`;
        ctx.beginPath();
        ctx.moveTo(q[0], q[1]);
        ctx.lineTo(m[0], m[1]);
        ctx.stroke();
      }
      q = m;
    }
  }
  for (const s of sky.stars) {
    if (s.a < 0.02) continue;
    ctx.globalAlpha = s.a * Math.max(0.5, Math.min(1, 1.25 - s.mag * 0.16));
    ctx.fillStyle = tint(s.bv);
    ctx.beginPath();
    ctx.arc(s.x, s.y, Math.max(0.85, 3.7 - s.mag * 0.68), 0, 7);
    ctx.fill();
  }
  ctx.globalAlpha = 1;
  ctx.textAlign = 'left';
  ctx.font = '400 13px "Hanken Grotesk", system-ui';
  for (const s of sky.named) {
    if (s === target || !usable(s) || (s.mag > 1.4 && s !== hover)) continue;
    if (target && Math.abs(s.y - target.y) < 18 && Math.abs(s.x - target.x) < 190) continue; // room for the target's name
    ctx.fillStyle = s === hover ? '#ececec' : `rgba(163,163,163,${(0.85 * s.a).toFixed(2)})`;
    ctx.fillText(s.name, s.x + 9, s.y + 1);
  }
  if (hover && hover !== target) {
    ctx.strokeStyle = '#c8c8c8';
    ctx.beginPath();
    ctx.arc(hover.x, hover.y, 10, 0, 7);
    ctx.stroke();
  }
  if (target) {
    // Line of sight, from the open end of the tube.
    const d = project(tube.az, tube.alt), tip = 0.86 * 100 * k;
    const x0 = cx + d[0] * tip, y0 = cy + d[1] * tip, x1 = cx + d[0] * R, y1 = cy + d[1] * R;
    const L = Math.hypot(x1 - x0, y1 - y0) || 1, r = 13;
    const g = ctx.createLinearGradient(x0, y0, x1, y1);
    g.addColorStop(0, 'rgba(227,167,75,0.15)');
    g.addColorStop(1, following ? 'rgba(227,167,75,0.95)' : 'rgba(227,167,75,0.5)');
    ctx.strokeStyle = g;
    ctx.lineWidth = 1.3;
    ctx.beginPath();
    ctx.moveTo(x0, y0);
    ctx.lineTo(x1 - ((x1 - x0) / L) * r, y1 - ((y1 - y0) / L) * r);
    ctx.stroke();
    ctx.strokeStyle = '#e3a74b';
    ctx.beginPath();
    ctx.arc(x1, y1, r, 0, 7);
    ctx.stroke();
    ctx.fillStyle = following ? '#e3a74b' : '#ececec';
    ctx.font = '500 15px "Hanken Grotesk", system-ui';
    const left = target.x + 24 + ctx.measureText(target.name).width > W;
    ctx.textAlign = left ? 'right' : 'left';
    ctx.fillText(target.name, target.x + (left ? -20 : 20), target.y + 1);
  }
  telescope();
}

function drive(dt) {
  if (!target) return;
  const axis = (e, v) => {
    const want = Math.sign(e) * Math.min(48, Math.sqrt(2 * 46 * Math.abs(e)));
    const dv = 95 * dt;
    return v + Math.max(-dv, Math.min(dv, want - v));
  };
  const ea = ((target.az - tube.az + 540) % 360) - 180, eh = target.alt - tube.alt;
  if (following || (Math.abs(ea) < 0.25 && Math.abs(eh) < 0.25)) {
    following = true;
    Object.assign(tube, { az: target.az, alt: target.alt, va: 0, vh: 0 });
    return;
  }
  tube.va = axis(ea, tube.va);
  tube.vh = axis(eh, tube.vh);
  tube.az = (tube.az + tube.va * dt + 360) % 360;
  tube.alt += tube.vh * dt;
}

let last = 0, raf = 0, seen = true, count = 0;
function frame(t) {
  raf = 0;
  const dt = Math.min(0.05, (t - last) / 1000 || 0);
  last = t;
  night += dt * 1000 * SPEED;
  if (night > 9 * 3600000) night = 0;
  drive(dt);
  draw();
  if (count++ % 12 === 0) {
    tell();
    offer();
  }
  if (seen && !still.matches) raf = requestAnimationFrame(frame);
}
const wake = () => {
  if (!raf && sky && seen) raf = requestAnimationFrame(frame);
};

const nearest = (e) => {
  const b = canvas.getBoundingClientRect(), x = e.clientX - b.left, y = e.clientY - b.top;
  let best = null, bd = e.pointerType === 'touch' ? 34 : 24;
  for (const s of sky.named) {
    const d = Math.hypot(s.x - x, s.y - y) + s.mag * 2;
    if (d < bd && usable(s)) [best, bd] = [s, d];
  }
  return best;
};

try {
  const d = await (await fetch('sky.json')).json();
  const stars = d.stars.map(([ra, dec, mag, bv, name, rank]) => ({ ra, dec, mag, bv, name, rank }));
  sky = { stars, named: stars.filter((s) => s.name), lines: d.lines };
  layout();
  new ResizeObserver(() => {
    layout();
    if (still.matches) draw();
  }).observe(canvas);
  new IntersectionObserver(([e]) => {
    seen = e.isIntersecting;
    wake();
  }).observe(canvas);
  canvas.addEventListener('pointermove', (e) => {
    hover = nearest(e);
    canvas.style.cursor = hover ? 'pointer' : '';
    if (still.matches) draw();
  });
  canvas.addEventListener('pointerleave', () => (hover = null));
  canvas.addEventListener('click', (e) => choose(nearest(e)));
  still.addEventListener('change', wake);
  let best = -1;
  for (let t = 0; t <= 5 * 3600000; t += 900000) {
    sidereal = lst(dusk + t);
    let score = 0;
    for (const s of sky.named) {
      place(s);
      if (usable(s)) score += 2.6 - s.mag;
    }
    if (score > best) [best, night] = [score, t];
  }
  hero.classList.add('ready');
  wake();
} catch (e) {
  console.error('sky:', e);
}
