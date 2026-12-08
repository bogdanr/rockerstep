// Push-to radar: full screen. The target dot moves toward the centre as the scope gets closer
// (log distance scale); big words say which way to push; "In the field!" on arrival.
import { useEffect, useRef } from 'preact/hooks';
import { html, Icon } from './html.js';
import { store, useStore, subscribe, setPrefs } from './store.js';
import { call } from './conn.js';
import { Action, Toggle } from './kit.js';
import { closeOverlay } from './router.js';
import { radarModel, radarRings } from '../lib/radar.js';
import { eyepieceOf } from './data.js';

const INNER = 0.2;

function drawRadar(cv, m, field, colors) {
  const dpr = Math.min(window.devicePixelRatio || 1, 2);
  const w = cv.clientWidth, h = cv.clientHeight;
  if (cv.width !== Math.round(w * dpr)) cv.width = Math.round(w * dpr);
  if (cv.height !== Math.round(h * dpr)) cv.height = Math.round(h * dpr);
  const ctx = cv.getContext('2d');
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  ctx.clearRect(0, 0, w, h);
  const R = Math.min(w, h) / 2 - 8, cx = w / 2, cy = h / 2;
  ctx.lineWidth = 1;
  ctx.font = '12px system-ui, sans-serif';
  ctx.textAlign = 'left';
  for (const ring of radarRings(field, INNER)) {
    ctx.strokeStyle = ring.field ? colors.red : colors.rule;
    ctx.lineWidth = ring.field ? 2 : 1;
    ctx.setLineDash(ring.field ? [] : [3, 5]);
    ctx.beginPath();
    ctx.arc(cx, cy, ring.r * R, 0, 6.2832);
    ctx.stroke();
    ctx.setLineDash([]);
    if (!ring.field) {
      ctx.fillStyle = colors.ink3;
      ctx.fillText(ring.label, cx + ring.r * R * 0.71 + 3, cy - ring.r * R * 0.71 - 3);
    }
  }
  ctx.strokeStyle = colors.rule;
  ctx.beginPath();
  ctx.moveTo(cx - R, cy); ctx.lineTo(cx + R, cy);
  ctx.moveTo(cx, cy - R); ctx.lineTo(cx, cy + R);
  ctx.stroke();
  ctx.fillStyle = colors.ink3;
  ctx.textAlign = 'center';
  ctx.fillText('up', cx, cy - R + 14);
  ctx.fillText('down', cx, cy + R - 6);
  ctx.textAlign = 'left';
  ctx.fillText('left', cx - R + 4, cy - 6);
  ctx.textAlign = 'right';
  ctx.fillText('right', cx + R - 4, cy - 6);
  if (!m) return;
  const x = cx + m.x * R, y = cy - m.y * R;
  // Line from the centre (the scope) to the target.
  ctx.strokeStyle = colors.ink2;
  ctx.lineWidth = 2;
  ctx.beginPath();
  ctx.moveTo(cx, cy);
  ctx.lineTo(x, y);
  ctx.stroke();
  ctx.fillStyle = m.inField ? colors.ink1 : colors.red;
  ctx.beginPath();
  ctx.arc(x, y, m.inField ? 14 : 11, 0, 6.2832);
  ctx.fill();
}

export function RadarOverlay() {
  const cv = useRef();
  const s = useStore((x) => {
    const t = x.st?.mount?.target;
    return {
      name: t?.name, has: !!t, inField: !!t?.inField, dist: t?.dist, dAz: t?.dAz, dAlt: t?.dAlt, alt: t?.alt,
      reachable: t?.reachable, leds: !!x.st?.leds?.radar, vibrate: x.prefs.vibrate, aligned: !!x.st?.mount?.aligned,
      free: !!x.st?.mount?.axes?.every((a) => a.free), field: eyepieceOf(x).radius, epName: eyepieceOf(x).name,
    };
  });
  const m = s.has ? radarModel({ dAz: s.dAz, dAlt: s.dAlt, dist: s.dist, inField: s.inField, alt: s.alt }, s.field, INNER) : null;
  const wasIn = useRef(false);
  useEffect(() => {
    // Vibrate on arrival (Chrome only allows it after the user has touched the page).
    if (s.inField && !wasIn.current && s.vibrate && navigator.vibrate && (!navigator.userActivation || navigator.userActivation.hasBeenActive)) navigator.vibrate([120, 80, 120]);
    wasIn.current = s.inField;
  }, [s.inField]);
  useEffect(() => {
    const cs = getComputedStyle(document.documentElement);
    const colors = { red: cs.getPropertyValue('--red'), rule: cs.getPropertyValue('--rule-1'), ink1: cs.getPropertyValue('--ink-1'), ink2: cs.getPropertyValue('--ink-2'), ink3: cs.getPropertyValue('--ink-3') };
    const paint = () => {
      const t = store.st?.mount?.target;
      const f = eyepieceOf(store).radius;
      if (cv.current) drawRadar(cv.current, t ? radarModel(t, f, INNER) : null, f, colors);
    };
    paint();
    const unsub = subscribe(paint);
    window.addEventListener('resize', paint);
    return () => {
      unsub();
      window.removeEventListener('resize', paint);
    };
  }, []);
  const close = () => closeOverlay('radar');
  return html`<div class="radar" role="dialog" aria-label="Push-to radar">
    <div class="radar-head">
      <div class="grow"><h1>${s.name || 'No target'}</h1>
        <p class="small muted">${s.has ? `${m ? m.distText : ''} away · field of your ${s.epName} is the inner circle` : 'Pick an object and tap Guide me.'}</p></div>
      <button class="icon-btn" onClick=${close} aria-label="Close"><${Icon} name="close" /></button>
    </div>
    <div class="radar-canvas"><canvas ref=${cv}></canvas></div>
    ${s.inField
      ? html`<div class="arrived" role="status">In the field!</div>`
      : m && html`<div class="radar-words">
          <div class=${'radar-word' + (m.h ? '' : ' done')}><b>${m.h ? html`${m.h.dir === 'left' ? '◀ ' : ''}${m.h.text.split(' ')[1]}${m.h.dir === 'right' ? ' ▶' : ''}` : '✓'}</b><span>${m.h ? `turn ${m.h.dir}` : 'left-right is good'}</span></div>
          <div class=${'radar-word' + (m.v ? '' : ' done')}><b>${m.v ? html`${m.v.dir === 'up' ? '▲ ' : '▼ '}${m.v.text.split(' ')[1]}` : '✓'}</b><span>${m.v ? (m.v.dir === 'up' ? 'raise the tube' : 'lower the tube') : 'up-down is good'}</span></div>
        </div>`}
    ${s.has && s.reachable === false && html`<p class="center small">The target is outside the mount's limits or below the horizon.</p>`}
    <div style="margin-top:10px">
      <${Toggle} label="LED radar on the telescope" help="The red lights on the rocker box show the way too" on=${s.leds}
        onChange=${(v) => call('leds.radar', { on: v }).catch(() => {})} />
      <${Toggle} label="Vibrate on arrival" on=${s.vibrate} onChange=${(v) => setPrefs({ vibrate: v })} />
      ${!s.free && html`<p class="small muted">The drives are engaged: use the arrows (Scope button), or free them to push by hand.</p>`}
      ${!s.free && html`<${Action} cls="small" onClick=${() => call('mount.drives', { on: false })}>Free the drives to push by hand</${Action}>`}
    </div>
  </div>`;
}
