// Moving the telescope by hand from the phone: press-and-hold pad (mount.jog every 100 ms while held,
// 0,0 on release; the telescope also stops by itself 450 ms after the last one), speeds, STOP,
// tracking, park, drives.
import { useEffect, useRef, useState } from 'preact/hooks';
import { html, Icon } from './html.js';
import { useStore, toast } from './store.js';
import { call, send, isOpen } from './conn.js';
import { Action, Seg, Toggle } from './kit.js';
import { fmtDeg, fmtRA, fmtDec, fmtAngle } from '../lib/format.js';

// ---------- jog loop
let timer = 0;
let cur = [0, 0];
let warned = false;
// Send one jog command; if the telescope refuses (a drive is free, parked, ...), say why once per press.
function jogOnce(az, alt) {
  if (!isOpen()) return stopJog();
  call('mount.jog', { az, alt }).catch((e) => {
    if (!warned && e.code !== 'OFFLINE' && e.code !== 'TIMEOUT') {
      warned = true;
      toast(e.message, { error: true, ms: 5000 });
    }
  });
}
export function jog(az, alt) {
  if (!az && !alt) return stopJog();
  if (!timer) warned = false;
  cur = [az, alt];
  jogOnce(az, alt);
  if (!timer) timer = setInterval(() => jogOnce(cur[0], cur[1]), 100);
}
export function stopJog() {
  if (timer) {
    clearInterval(timer);
    timer = 0;
  }
  if (cur[0] || cur[1]) send('mount.jog', { az: 0, alt: 0 });
  cur = [0, 0];
}
export function stopAll() {
  stopJog();
  return call('mount.stop').catch((e) => toast(e.message, { error: true }));
}

if (typeof window !== 'undefined') {
  // Keyboard arrows (desktop): hold to move.
  const keys = new Set();
  const apply = () => {
    const az = (keys.has('ArrowRight') ? 1 : 0) - (keys.has('ArrowLeft') ? 1 : 0);
    const alt = (keys.has('ArrowUp') ? 1 : 0) - (keys.has('ArrowDown') ? 1 : 0);
    jog(az, alt);
  };
  window.addEventListener('keydown', (e) => {
    if (!e.key.startsWith('Arrow') || /input|textarea/i.test(document.activeElement?.tagName || '')) return;
    e.preventDefault();
    if (!keys.has(e.key)) {
      keys.add(e.key);
      apply();
    }
  });
  window.addEventListener('keyup', (e) => {
    if (keys.delete(e.key)) apply();
  });
  window.addEventListener('blur', () => {
    keys.clear();
    stopJog();
  });
  document.addEventListener('visibilitychange', () => document.visibilityState !== 'visible' && stopJog());
}

// ---------- the pad
// The pad's centre: STOP. It acts on the press (not on the release), answers the press visibly, and is
// only an outline while there is nothing to stop.
export function StopHub({ live, onStop }) {
  const [hit, setHit] = useState(false);
  const timer = useRef(0);
  useEffect(() => () => clearTimeout(timer.current), []);
  const fire = () => {
    onStop();
    setHit(true);
    // A short buzz where the phone has one (browsers only allow it after a real touch).
    if (navigator.vibrate && navigator.userActivation?.isActive) navigator.vibrate(40);
    clearTimeout(timer.current);
    timer.current = setTimeout(() => setHit(false), 700);
  };
  return html`<button class=${'hub' + (hit ? ' hit' : live ? '' : ' idle')} aria-label="Stop"
    onPointerDown=${(e) => { e.preventDefault(); e.stopPropagation(); fire(); }}
    onClick=${(e) => e.detail === 0 && fire()}>${hit ? 'Stopped' : 'STOP'}</button>`;
}

// One round pad: the touch position picks the direction (8 ways); the centre is STOP.
export function Pad({ small }) {
  const ref = useRef();
  const [dir, setDir] = useState(null);
  const active = useRef(false);
  // STOP also ends tracking, so tracking counts as something to stop.
  const busy = useStore((s) => {
    const mt = s.st?.mount;
    return !!mt && !!(mt.slewing || mt.tracking || mt.state === 'jogging' || mt.state === 'parking');
  });
  const pick = (e) => {
    const r = ref.current.getBoundingClientRect();
    const x = (e.clientX - r.left) / r.width - 0.5, y = (e.clientY - r.top) / r.height - 0.5;
    const d = Math.hypot(x, y);
    if (d < 0.19) return [0, 0, x, y];
    const a = Math.atan2(-y, x); // 0 = right, pi/2 = up
    const sector = Math.round(a / (Math.PI / 4));
    const vx = Math.round(Math.cos((sector * Math.PI) / 4)), vy = Math.round(Math.sin((sector * Math.PI) / 4));
    return [vx, vy, x, y];
  };
  const down = (e) => {
    if (e.target.closest('.hub')) return;
    e.preventDefault();
    ref.current.setPointerCapture(e.pointerId);
    active.current = true;
    const [az, alt, x, y] = pick(e);
    setDir({ az, alt, x, y });
    jog(az, alt);
  };
  const move = (e) => {
    if (!active.current) return;
    const [az, alt, x, y] = pick(e);
    setDir({ az, alt, x, y });
    if (az !== cur[0] || alt !== cur[1]) jog(az, alt);
  };
  const up = () => {
    if (!active.current) return;
    active.current = false;
    setDir(null);
    stopJog();
  };
  useEffect(() => () => stopJog(), []);
  const on = (n) => dir && ((n === 'up' && dir.alt > 0) || (n === 'down' && dir.alt < 0) || (n === 'left' && dir.az < 0) || (n === 'right' && dir.az > 0));
  return html`<div class="pad-wrap">
    <div ref=${ref} class=${'pad' + (small ? ' small' : '') + (dir ? ' active' : '')} onPointerDown=${down} onPointerMove=${move}
      onPointerUp=${up} onPointerCancel=${up} onLostPointerCapture=${up} role="group" aria-label="Move the telescope: press and hold">
      ${['up', 'down', 'left', 'right'].map((n) => html`<span class=${`arrow a-${n}` + (on(n) ? ' on' : '')}><${Icon} name=${n} /></span>`)}
      ${dir && (dir.az || dir.alt) ? html`<span class="pad-dot" style=${`left:${(0.5 + dir.x) * 100}%;top:${(0.5 + dir.y) * 100}%`}></span>` : null}
      <${StopHub} live=${busy || !!(dir && (dir.az || dir.alt))} onStop=${stopAll} />
    </div>
  </div>`;
}

export function SpeedPicker() {
  const { speed, jogCfg } = useStore((s) => ({ speed: s.st?.mount?.speed ?? 2, jogCfg: s.settings?.mount?.jog }));
  const names = ['Fine', 'Slow', 'Medium', 'Fast'];
  const sub = (i) => {
    const v = jogCfg ? jogCfg[i] : [4, 16, 240, 0][i];
    if (i === 3 && !v) return 'max';
    return v >= 60 ? `${Math.round(v / 240 * 10) / 10}°/s`.replace('.0°', '°') : `${v}×`;
  };
  return html`<${Seg} label="Speed" value=${speed} onChange=${(i) => call('mount.speed', { index: i }).catch((e) => toast(e.message, { error: true }))}
    options=${names.map((n, i) => [i, html`<span>${n}<br /><small class="muted">${sub(i)}</small></span>`])} />`;
}

// The control sheet content.
export function ControlPanel() {
  const m = useStore((s) => {
    const mt = s.st?.mount;
    return {
      ok: !!mt, state: mt?.state, tracking: mt?.tracking, parked: mt?.parked, aligned: mt?.aligned,
      az: mt?.az, alt: mt?.alt, raJ: mt?.raJ, decJ: mt?.decJ,
      slip: mt?.axes?.some((a) => a.slip), free: mt?.axes?.some((a) => a.free), userFree: mt?.axes?.every((a) => a.userFree),
      slipAz: mt?.axes?.[0]?.slip, slipAlt: mt?.axes?.[1]?.slip, target: mt?.target?.name, dist: mt?.target?.dist,
      rate: mt?.rate, counting: mt?.axes?.some((a) => a.sensor === false),
    };
  });
  const drivesOn = () => call('mount.drives', { on: true });
  return html`<div class="ctl">
    ${m.slip && html`<div class="warn-box">
      <p><b>${m.slipAz && m.slipAlt ? 'Both drives' : m.slipAz ? 'The azimuth drive' : 'The altitude drive'} slipped or ${m.slipAz && m.slipAlt ? 'were' : 'was'} pushed by hand.</b></p>
      <p class="soft small" style="margin-top:6px">That is fine: the encoders still know where the telescope points. If a tension screw is loose, tighten it, then tap Drives on to drive again.</p>
      <div style="margin-top:10px"><${Action} cls="primary wide" onClick=${drivesOn}>Drives on</${Action}></div>
    </div>`}
    <div class="readout">
      <div><b>${fmtDeg(m.alt)}</b><span>altitude</span></div>
      <div><b>${fmtDeg(m.az)}</b><span>azimuth</span></div>
      <div><b class="tiny">${m.raJ != null ? fmtRA(m.raJ, { seconds: false }) : '—'}</b><span>RA</span></div>
      <div><b class="tiny">${m.decJ != null ? fmtDec(m.decJ, { seconds: false }) : '—'}</b><span>Dec</span></div>
    </div>
    ${m.target && html`<p class="center small soft">Target ${m.target}${m.dist != null ? `, ${fmtAngle(m.dist)} away` : ''}</p>`}
    <${Pad} />
    <${SpeedPicker} />
    <div style="margin-top:6px">
      <${Toggle} label="Tracking" help="Follow the sky as the Earth turns" on=${m.tracking}
        onChange=${(v) => call('mount.track', { on: v }).catch((e) => toast(e.message, { error: true }))} />
      ${m.tracking && html`<${Seg} label="Tracking rate" value=${m.rate || 'sidereal'} onChange=${(r) => call('mount.trackRate', { rate: r }).catch((e) => toast(e.message, { error: true }))}
        options=${[['sidereal', 'Stars'], ['lunar', 'Moon'], ['solar', 'Sun']]} />`}
    </div>
    <div class="row-btns" style="margin-top:12px">
      ${m.parked
        ? html`<${Action} onClick=${() => call('mount.unpark')}>Unpark</${Action}>`
        : html`<${Action} onClick=${() => call('mount.park')} confirm=${{ title: 'Park the telescope?', text: 'It moves to its park position and stops tracking.', ok: 'Park' }}>Park</${Action}>`}
      ${m.userFree
        ? html`<${Action} onClick=${drivesOn}>Drives on</${Action}>`
        : html`<${Action} onClick=${() => call('mount.drives', { on: false })}
            confirm=${{ title: 'Free the drives?', text: m.counting ? 'The motors let go so you can push the telescope by hand. Without angle sensors the position is lost: set the tube level and align again afterwards.' : 'The motors let go so you can push the telescope by hand (push-to). The position stays known. Loosen the tension screws if you want it to move freely.', ok: 'Free them' }}>Free drives</${Action}>`}
    </div>
  </div>`;
}

// Is the mount moving (for the floating STOP button)?
export function useMoving() {
  return useStore((s) => {
    const mt = s.st?.mount;
    return !!mt && (mt.slewing || mt.state === 'jogging' || mt.state === 'parking');
  });
}

