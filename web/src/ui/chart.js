// Sky chart: canvas, horizon-up stereographic view (good from a 1° finder view to the whole sky),
// touch pan/zoom, tap to open an object. Draws stars by magnitude, constellation lines on the
// sphere, deep-sky symbols, planets, the local horizon, the target and the scope with its field.
import { useEffect, useRef, useState } from 'preact/hooks';
import { html, Icon } from './html.js';
import { store, useStore, subscribe } from './store.js';
import { siteOf, eyepieceOf, loadCatalogs } from './data.js';
import { openOverlay } from './router.js';
import { makeProjector, panView, zoomView, clipRuns } from '../lib/projection.js';
import { makeFrame } from '../lib/coords.js';
import { mul3, vecAzAlt, dot, clamp, D2R } from '../lib/vec.js';
import { normalizeHorizon, horizonAlt } from '../lib/horizon.js';
import { bodyInfo, PLANETS } from '../lib/sky.js';
import { dsoTitle } from '../lib/catalog.js';
import { ratingOf } from '../lib/describe.js';
import { resolveKey, positionNow } from './objects.js';
import { compass8 } from '../lib/format.js';

const loadView = () => {
  try {
    const v = JSON.parse(sessionStorage.getItem('dob.view') || 'null');
    if (v && isFinite(v.az)) return v;
  } catch (e) {
    /* ignore */
  }
  return { az: 180, alt: 40, fov: 140 };
};

function palette() {
  const cs = getComputedStyle(document.documentElement);
  const v = (n) => cs.getPropertyValue(n).trim();
  const day = document.documentElement.classList.contains('day');
  return {
    day, bg: v('--sky-chart-bg') || '#000', ink1: v('--ink-1'), ink2: v('--ink-2'), ink3: v('--ink-3'), ink4: v('--ink-4'),
    rule1: v('--rule-1'), rule2: v('--rule-2'), ground: v('--raise-1'), red: v('--red'),
    star: day ? '#1c1915' : v('--ink-1'),
  };
}

const DSO_MAJOR = (o) => o.m || o.c || ratingOf(o) || (o.name && o.mag != null && o.mag < 10);

export function ChartScreen({ centreKey }) {
  const wrap = useRef();
  const canvas = useRef();
  const view = useRef(loadView());
  const hits = useRef([]);
  const dirty = useRef(true);
  const [info, setInfo] = useState('');
  const catReady = useStore((s) => !!s.cat);
  const theme = useStore((s) => `${s.prefs.theme}|${s.prefs.dim}`);
  const pal = useRef(null);

  useEffect(() => {
    if (!catReady) loadCatalogs();
  }, [catReady]);
  useEffect(() => {
    pal.current = null;
    dirty.current = true;
  }, [theme]);

  // Centre on a requested object (from the object card).
  useEffect(() => {
    if (!centreKey || !store.cat) return;
    const site = siteOf();
    const obj = resolveKey(store.cat, centreKey, Date.now(), site);
    const p = obj && site ? positionNow(obj, site) : null;
    if (p) {
      view.current = { ...view.current, az: p.az, alt: clamp(p.alt, -10, 90), fov: Math.min(view.current.fov, 20) };
      view.current.highlight = centreKey;
      dirty.current = true;
    }
  }, [centreKey, catReady]);

  useEffect(() => {
    const cv = canvas.current, el = wrap.current;
    let raf = 0, w = 0, h = 0, dpr = 1;
    const resize = () => {
      dpr = Math.min(window.devicePixelRatio || 1, 2);
      w = el.clientWidth;
      h = el.clientHeight;
      cv.width = Math.round(w * dpr);
      cv.height = Math.round(h * dpr);
      dirty.current = true;
    };
    const ro = new ResizeObserver(resize);
    ro.observe(el);
    resize();
    const loop = () => {
      raf = requestAnimationFrame(loop);
      if (!dirty.current || !w) return;
      dirty.current = false;
      const v = { ...view.current, w, h };
      const ctx = cv.getContext('2d');
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
      if (!pal.current) pal.current = palette();
      hits.current = draw(ctx, v, pal.current);
      sessionStorage.setItem('dob.view', JSON.stringify({ az: v.az, alt: v.alt, fov: v.fov }));
      setInfo(`${Math.round(v.fov)}° wide · looking ${compass8(v.az)}, ${Math.round(v.alt)}° up`);
    };
    raf = requestAnimationFrame(loop);
    // Redraw on state updates (reticle), at most 10 Hz, and every 20 s (the sky turns).
    let lastState = 0;
    const unsub = subscribe(() => {
      const now = performance.now();
      if (now - lastState > 100) {
        lastState = now;
        dirty.current = true;
      }
    });
    const slow = setInterval(() => (dirty.current = true), 20000);
    return () => {
      cancelAnimationFrame(raf);
      ro.disconnect();
      unsub();
      clearInterval(slow);
    };
  }, []);

  // ---------- gestures
  useEffect(() => {
    const el = wrap.current;
    const pts = new Map();
    let start = null, moved = false, lastTap = 0;
    const setView = (nv) => {
      view.current = { ...view.current, ...nv };
      dirty.current = true;
    };
    const down = (e) => {
      el.setPointerCapture(e.pointerId);
      pts.set(e.pointerId, { x: e.clientX, y: e.clientY });
      moved = false;
      start = { x: e.clientX, y: e.clientY, t: Date.now() };
    };
    const move = (e) => {
      if (!pts.has(e.pointerId)) return;
      const prev = pts.get(e.pointerId);
      const cur = { x: e.clientX, y: e.clientY };
      const r = el.getBoundingClientRect();
      if (pts.size === 1) {
        const dx = cur.x - prev.x, dy = cur.y - prev.y;
        if (Math.hypot(cur.x - start.x, cur.y - start.y) > 6) moved = true;
        if (moved) setView(panView({ ...view.current, w: r.width, h: r.height }, dx, dy));
      } else if (pts.size === 2) {
        moved = true;
        const [a, b] = [...pts.entries()];
        const other = a[0] === e.pointerId ? b[1] : a[1];
        const d0 = Math.hypot(prev.x - other.x, prev.y - other.y), d1 = Math.hypot(cur.x - other.x, cur.y - other.y);
        if (d0 > 10) {
          const mx = (cur.x + other.x) / 2 - r.left, my = (cur.y + other.y) / 2 - r.top;
          setView(zoomView({ ...view.current, w: r.width, h: r.height }, d1 / d0, mx, my));
        }
      }
      pts.set(e.pointerId, cur);
    };
    const up = (e) => {
      if (!pts.has(e.pointerId)) return;
      pts.delete(e.pointerId);
      if (pts.size === 0 && !moved && start && Date.now() - start.t < 500) {
        const r = el.getBoundingClientRect();
        const x = e.clientX - r.left, y = e.clientY - r.top;
        const now = Date.now();
        if (now - lastTap < 300) {
          setView(zoomView({ ...view.current, w: r.width, h: r.height }, 2, x, y));
          lastTap = 0;
          return;
        }
        lastTap = now;
        const hit = pick(hits.current, x, y);
        if (hit) {
          view.current.highlight = hit.key;
          dirty.current = true;
          openOverlay('o', hit.key);
        }
      }
    };
    const wheel = (e) => {
      e.preventDefault();
      const r = el.getBoundingClientRect();
      setView(zoomView({ ...view.current, w: r.width, h: r.height }, Math.exp(-e.deltaY / 400), e.clientX - r.left, e.clientY - r.top));
    };
    el.addEventListener('pointerdown', down);
    el.addEventListener('pointermove', move);
    el.addEventListener('pointerup', up);
    el.addEventListener('pointercancel', up);
    el.addEventListener('wheel', wheel, { passive: false });
    return () => {
      el.removeEventListener('pointerdown', down);
      el.removeEventListener('pointermove', move);
      el.removeEventListener('pointerup', up);
      el.removeEventListener('pointercancel', up);
      el.removeEventListener('wheel', wheel);
    };
  }, []);

  const zoom = (f) => {
    const el = wrap.current;
    view.current = { ...view.current, ...zoomView({ ...view.current, w: el.clientWidth, h: el.clientHeight }, f, el.clientWidth / 2, el.clientHeight / 2) };
    dirty.current = true;
  };
  const centreScope = () => {
    const mt = store.st?.mount;
    if (!mt) return;
    view.current = { ...view.current, az: mt.az, alt: clamp(mt.alt, -10, 90), fov: Math.min(view.current.fov, 15) };
    dirty.current = true;
  };
  const whole = () => {
    view.current = { ...view.current, az: view.current.az, alt: 45, fov: 180 };
    dirty.current = true;
  };
  return html`<div class="chart-wrap" ref=${wrap}>
    <canvas ref=${canvas} aria-label="Sky chart"></canvas>
    ${!catReady && html`<div class="chart-loading">Loading the sky catalogue…</div>`}
    <div class="chart-tools">
      <button class="icon-btn" onClick=${centreScope} aria-label="Centre on the telescope"><${Icon} name="target" /></button>
      <button class="icon-btn" onClick=${() => zoom(2)} aria-label="Zoom in"><${Icon} name="plus" /></button>
      <button class="icon-btn" onClick=${() => zoom(0.5)} aria-label="Zoom out"><svg viewBox="0 0 24 24" width="24" height="24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round"><path d="M5 12h14" /></svg></button>
      <button class="icon-btn" onClick=${whole} aria-label="Whole sky"><${Icon} name="full" /></button>
    </div>
    <div class="chart-info">${info}</div>
  </div>`;
}

function pick(hits, x, y) {
  let best = null, bestD = 26;
  for (const h of hits) {
    const d = Math.hypot(h.x - x, h.y - y) - (h.r || 0) * 0.5;
    if (d < bestD || (best && d === bestD && h.prio > best.prio)) {
      bestD = d;
      best = h;
    }
  }
  return best;
}

function draw(ctx, v, P) {
  const { w, h } = v;
  const hits = [];
  ctx.fillStyle = P.bg;
  ctx.fillRect(0, 0, w, h);
  const st = store.st;
  const cat = store.cat;
  const site = siteOf();
  if (!site) {
    ctx.fillStyle = P.ink3;
    ctx.font = '15px system-ui, sans-serif';
    ctx.textAlign = 'center';
    ctx.fillText('Set your location to see the sky chart', w / 2, h / 2);
    return hits;
  }
  const ms = Date.now();
  const frame = makeFrame(ms, site.lat, site.lon);
  const p = makeProjector(v);
  const { project, minDot, center: c } = p;
  const fov = p.fov;
  const pxDeg = p.pxPerDeg;
  const on = (x, y, m = 20) => x > -m && y > -m && x < w + m && y < h + m;

  // Ground and local horizon (filled at the end, over the stars, to dim what is below it).
  const hzPts = normalizeHorizon(store.user.horizon || []);
  const flat = store.settings?.mount?.horizonAlt ?? 0;
  const ground = [];
  for (let az = 0; az <= 360; az += 2) ground.push(vecAzAlt(az, Math.max(0, horizonAlt(hzPts, az, flat))));
  for (let az = 360; az >= 0; az -= 10) ground.push(vecAzAlt(az, -60));
  ground.push(ground[0]);
  const placed = [];
  const label = (text, x, y, color, font) => {
    ctx.font = font;
    const tw = ctx.measureText(text).width;
    const box = [x, y - 8, x + tw, y + 8];
    for (const b of placed) if (box[0] < b[2] && box[2] > b[0] && box[1] < b[3] && box[3] > b[1]) return;
    placed.push(box);
    ctx.fillStyle = color;
    ctx.fillText(text, x, y);
  };

  // Alt/az grid.
  ctx.lineWidth = 1;
  const strokeRuns = (pts, style, width = 1, dash = null) => {
    ctx.strokeStyle = style;
    ctx.lineWidth = width;
    ctx.setLineDash(dash || []);
    for (const run of clipRuns(pts, c, Math.max(minDot, -0.8))) {
      ctx.beginPath();
      run.forEach((q, i) => {
        const s = project(q);
        i ? ctx.lineTo(s[0], s[1]) : ctx.moveTo(s[0], s[1]);
      });
      ctx.stroke();
    }
    ctx.setLineDash([]);
  };
  for (const alt of [0, 30, 60]) {
    const pts = [];
    for (let az = 0; az <= 360; az += 2) pts.push(vecAzAlt(az, alt));
    strokeRuns(pts, alt === 0 ? P.ink3 : P.rule2, alt === 0 ? 1.5 : 1, alt === 0 ? null : [4, 6]);
  }
  for (let az = 0; az < 360; az += 45) {
    const pts = [];
    for (let alt = 0; alt <= 88; alt += 4) pts.push(vecAzAlt(az, alt));
    strokeRuns(pts, P.rule2, 1, [2, 8]);
  }
  if (hzPts.length) {
    const pts = [];
    for (let az = 0; az <= 360; az += 2) pts.push(vecAzAlt(az, horizonAlt(hzPts, az, flat)));
    strokeRuns(pts, P.ink3, 1.5);
  }
  ctx.textBaseline = 'middle';

  if (cat) {
    const m = frame.m;
    // Constellation lines.
    if (store.prefs.chartLines !== false && fov > 6) {
      ctx.strokeStyle = P.rule1;
      ctx.lineWidth = 1;
      for (const line of cat.lines.lines) {
        const pts = line.pts.map((q) => mul3(m, q));
        for (const run of clipRuns(pts, c, minDot)) {
          ctx.beginPath();
          run.forEach((q, i) => {
            const s = project(q);
            i ? ctx.lineTo(s[0], s[1]) : ctx.moveTo(s[0], s[1]);
          });
          ctx.stroke();
        }
      }
      if (fov > 25 && fov < 200) {
        ctx.textAlign = 'center';
        for (const l of cat.lines.labels) {
          const q = mul3(m, l.vec);
          if (dot(q, c) < minDot || q[2] < -0.05) continue;
          const s = project(q);
          if (on(s[0], s[1], 0)) label(l.name.toUpperCase(), s[0], s[1], P.ink4, '11px system-ui, sans-serif');
        }
        ctx.textAlign = 'left';
      }
    }
    // Stars.
    const S = cat.stars;
    const lim = clamp(4.6 + 2.4 * Math.log10(150 / fov), 3.5, 6.6);
    const k = clamp(0.9 + 0.35 * Math.log10(150 / fov), 0.8, 1.7);
    ctx.fillStyle = P.star;
    const labels = [];
    for (let i = 0; i < S.n; i++) {
      const mag = S.mag[i];
      if (mag > lim) continue;
      const q = mul3(m, [S.vec[i * 3], S.vec[i * 3 + 1], S.vec[i * 3 + 2]]);
      if (dot(q, c) < minDot) continue;
      const s = project(q);
      if (!on(s[0], s[1])) continue;
      const r = Math.max(0.55, (lim - mag + 1.2) * k * 0.62);
      if (q[2] < 0) ctx.globalAlpha = 0.35;
      ctx.beginPath();
      ctx.arc(s[0], s[1], r, 0, 6.2832);
      ctx.fill();
      ctx.globalAlpha = 1;
      if (mag < lim - 1.5 || mag < 3.2) hits.push({ x: s[0], y: s[1], r, key: `star:${i}`, prio: 3 - mag });
      if (store.prefs.chartLabels !== false && S.name[i] && (mag < 1.6 || (fov < 60 && mag < 3) || fov < 20)) labels.push([S.name[i], s[0] + r + 3, s[1]]);
    }
    ctx.textAlign = 'left';
    for (const [t, x, y] of labels) label(t, x, y, P.ink3, '12px system-ui, sans-serif');

    // Deep-sky objects.
    if (store.prefs.chartDso !== false) {
      const dmag = fov > 60 ? 0 : clamp(9 + 4 * Math.log10(40 / fov), 9, 15);
      ctx.lineWidth = 1.2;
      for (const o of cat.dso) {
        const major = DSO_MAJOR(o);
        if (!major && (fov > 60 || o.mag == null || o.mag > dmag)) continue;
        if (fov > 100 && !(o.m || ratingOf(o) >= 2)) continue;
        const q = mul3(m, o.vec);
        if (dot(q, c) < minDot) continue;
        const s = project(q);
        if (!on(s[0], s[1], 40)) continue;
        const sizePx = o.maj ? (o.maj / 60) * pxDeg : 0;
        const r = Math.max(fov > 100 ? 3.5 : 4.5, sizePx / 2);
        ctx.strokeStyle = major ? P.ink2 : P.ink3;
        symbol(ctx, o, s[0], s[1], r, pxDeg);
        hits.push({ x: s[0], y: s[1], r, key: `dso:${o.id}`, prio: major ? 5 : 1 });
        if (store.prefs.chartLabels !== false && (major && (fov < 90 || o.m) || fov < 8)) {
          label(dsoTitle(o), s[0] + r + 3, s[1] + r * 0.4 + 2, major ? P.ink2 : P.ink3, '12px system-ui, sans-serif');
        }
      }
    }
  }

  ctx.fillStyle = P.day ? 'rgba(200,190,170,0.55)' : 'rgba(0,0,0,0.62)';
  for (const run of clipRuns(ground, c, Math.max(minDot, -0.8))) {
    ctx.beginPath();
    run.forEach((q, i) => {
      const s = project(q);
      i ? ctx.lineTo(s[0], s[1]) : ctx.moveTo(s[0], s[1]);
    });
    ctx.closePath();
    ctx.fill();
  }
  ctx.font = '600 14px system-ui, sans-serif';
  ctx.textAlign = 'center';
  ctx.textBaseline = 'middle';
  ctx.fillStyle = P.ink2;
  for (let az = 0; az < 360; az += 45) {
    const q = vecAzAlt(az, -1.5);
    if (dot(q, c) < minDot) continue;
    const s = project(q);
    if (on(s[0], s[1])) ctx.fillText(compass8(az), s[0], clamp(s[1] + 10, 12, h - 12));
  }

  ctx.textAlign = 'left';
  ctx.textBaseline = 'middle';

  // Sun, Moon, planets.
  ctx.font = '600 13px system-ui, sans-serif';
  for (const body of ['Sun', 'Moon', ...PLANETS]) {
    const b = bodyInfo(body, ms, site, frame);
    const q = vecAzAlt(b.az, b.alt);
    if (dot(q, c) < minDot) continue;
    const s = project(q);
    if (!on(s[0], s[1])) continue;
    const r = Math.max(body === 'Moon' || body === 'Sun' ? 7 : 4, ((b.diam / 3600) * pxDeg) / 2);
    ctx.fillStyle = P.ink1;
    ctx.strokeStyle = P.ink1;
    ctx.beginPath();
    ctx.arc(s[0], s[1], r, 0, 6.2832);
    if (body === 'Moon') {
      ctx.stroke();
      ctx.beginPath();
      // Lit fraction as a simple filled lens.
      const f = b.illum;
      ctx.ellipse(s[0], s[1], r * Math.abs(1 - 2 * f), r, 0, 0, 6.2832);
      ctx.arc(s[0], s[1], r, -Math.PI / 2, Math.PI / 2, false);
      ctx.fill();
    } else if (body === 'Sun') {
      ctx.lineWidth = 2;
      ctx.stroke();
      ctx.beginPath();
      ctx.arc(s[0], s[1], 2, 0, 6.2832);
      ctx.fill();
    } else ctx.fill();
    ctx.textAlign = 'left';
    label(body, s[0] + r + 4, s[1], P.ink1, '600 13px system-ui, sans-serif');
    hits.push({ x: s[0], y: s[1], r, key: body === 'Moon' ? 'moon' : body === 'Sun' ? 'sun' : `planet:${body}`, prio: 9 });
  }

  // Highlighted object.
  if (v.highlight && cat) {
    const obj = resolveKey(cat, v.highlight, ms, site);
    const pos = obj ? positionNow(obj, site, ms) : null;
    if (pos) {
      const q = vecAzAlt(pos.az, pos.alt);
      if (dot(q, c) > minDot) {
        const s = project(q);
        ctx.strokeStyle = P.red;
        ctx.lineWidth = 2;
        ctx.beginPath();
        ctx.arc(s[0], s[1], 16, 0, 6.2832);
        ctx.stroke();
      }
    }
  }

  // Target and scope.
  const mt = st && st.mount;
  if (mt && mt.target && mt.target.az != null) {
    const q = vecAzAlt(mt.target.az, mt.target.alt);
    if (dot(q, c) > minDot) {
      const s = project(q);
      ctx.strokeStyle = P.red;
      ctx.lineWidth = 2;
      const a = 12, g = 5;
      ctx.beginPath();
      for (const [dx, dy] of [[1, 1], [1, -1], [-1, 1], [-1, -1]]) {
        ctx.moveTo(s[0] + dx * g, s[1] + dy * a);
        ctx.lineTo(s[0] + dx * a, s[1] + dy * a);
        ctx.lineTo(s[0] + dx * a, s[1] + dy * g);
      }
      ctx.stroke();
      ctx.fillStyle = P.red;
      ctx.textAlign = 'left';
      ctx.fillText(mt.target.name || 'target', s[0] + 16, s[1] - 14);
    }
  }
  if (mt && mt.aligned && mt.az != null) {
    const q = vecAzAlt(mt.az, mt.alt);
    if (dot(q, c) > minDot) {
      const s = project(q);
      const field = eyepieceOf(store).radius;
      const rf = Math.max(6, field * pxDeg);
      ctx.strokeStyle = P.red;
      ctx.lineWidth = 2;
      ctx.beginPath();
      ctx.arc(s[0], s[1], rf, 0, 6.2832);
      ctx.stroke();
      ctx.lineWidth = 1.5;
      ctx.beginPath();
      const L = Math.max(rf + 14, 22);
      ctx.moveTo(s[0] - L, s[1]); ctx.lineTo(s[0] - rf - 3, s[1]);
      ctx.moveTo(s[0] + rf + 3, s[1]); ctx.lineTo(s[0] + L, s[1]);
      ctx.moveTo(s[0], s[1] - L); ctx.lineTo(s[0], s[1] - rf - 3);
      ctx.moveTo(s[0], s[1] + rf + 3); ctx.lineTo(s[0], s[1] + L);
      ctx.stroke();
    }
  }
  return hits;
}

function symbol(ctx, o, x, y, r, pxDeg) {
  ctx.beginPath();
  switch (o.type) {
    case 'G': case 'GPair': case 'GTrpl': case 'GGroup': {
      const ry = o.min && o.maj ? Math.max(2, r * (o.min / o.maj)) : r * 0.6;
      ctx.ellipse(x, y, r, ry, ((o.pa ?? 0) - 90) * D2R, 0, 6.2832);
      ctx.stroke();
      break;
    }
    case 'OCl': case '*Ass':
      ctx.setLineDash([2, 3]);
      ctx.arc(x, y, r, 0, 6.2832);
      ctx.stroke();
      ctx.setLineDash([]);
      break;
    case 'GCl':
      ctx.arc(x, y, r, 0, 6.2832);
      ctx.moveTo(x - r, y); ctx.lineTo(x + r, y);
      ctx.moveTo(x, y - r); ctx.lineTo(x, y + r);
      ctx.stroke();
      break;
    case 'PN':
      ctx.arc(x, y, Math.max(3, r * 0.6), 0, 6.2832);
      ctx.moveTo(x - r - 2, y); ctx.lineTo(x - r * 0.6, y);
      ctx.moveTo(x + r * 0.6, y); ctx.lineTo(x + r + 2, y);
      ctx.moveTo(x, y - r - 2); ctx.lineTo(x, y - r * 0.6);
      ctx.moveTo(x, y + r * 0.6); ctx.lineTo(x, y + r + 2);
      ctx.stroke();
      break;
    default:
      ctx.rect(x - r, y - r, 2 * r, 2 * r);
      ctx.stroke();
  }
}

