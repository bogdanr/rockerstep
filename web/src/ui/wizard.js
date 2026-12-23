// First-run setup wizard (shown until setupDone; always in the Dark theme). Every step can be skipped
// and revisited from Settings -> Setup wizard.
import { useEffect, useRef, useState } from 'preact/hooks';
import { html, Icon } from './html.js';
import { useStore, toast } from './store.js';
import { call } from './conn.js';
import { Action, Field, Seg, Steps } from './kit.js';
import { go, replace } from './router.js';
import { saveSettings, refreshSettings, scanWifi } from './data.js';
import { SiteEditor } from './settings.js';
import { DobView, endsOf } from './dobview.js';
import { StopHub } from './control.js';
import { fmtDeg } from '../lib/format.js';
import { wrap180 as wrap } from '../lib/vec.js';

export const STEPS = ['welcome', 'location', 'wifi', 'encoders', 'range', 'motors', 'done'];

function Foot({ i, next, skip = true, nextLabel = 'Next', nextDisabled, extra }) {
  return html`<div class="step-foot">
    ${extra}
    <div class="step-btns">
      ${i > 0 && html`<button class="btn" onClick=${() => replace(['setup', STEPS[i - 1]])}>Back</button>`}
      ${skip && i < STEPS.length - 1 && html`<button class="btn quiet" onClick=${() => replace(['setup', STEPS[i + 1]])}>Skip</button>`}
      <button class="btn primary" disabled=${nextDisabled} onClick=${next || (() => replace(['setup', STEPS[i + 1]]))}>${nextLabel}</button>
    </div>
  </div>`;
}

// Calls `fn` every `ms` while the step is open (the next call starts after the previous one returns).
function usePoll(fn, ms, on = true) {
  const f = useRef(fn);
  f.current = fn;
  useEffect(() => {
    if (!on) return;
    let alive = true, timer = 0;
    const tick = async () => {
      try {
        await f.current(() => alive);
      } catch (e) {
        /* offline for a moment: keep polling */
      }
      if (alive) timer = setTimeout(tick, ms);
    };
    tick();
    return () => {
      alive = false;
      clearTimeout(timer);
    };
  }, [on, ms]);
}

// Live encoder angles while the step is open.
function useEncoders(ms = 300) {
  const [enc, setEnc] = useState(null);
  const [err, setErr] = useState(null);
  usePoll(async (alive) => {
    try {
      const r = await call('wizard.encoders');
      if (alive()) {
        setEnc(r);
        setErr(null);
      }
    } catch (e) {
      if (alive()) setErr(e.message);
    }
  }, ms);
  return [enc, err];
}

const axesPatch = (axis, patch) => {
  const axes = [{}, {}];
  axes[axis] = patch;
  return { axes };
};

function Welcome({ i }) {
  return html`<div class="fields">
    <h1>Set up the telescope</h1>
    <p class="lead">About ten minutes, in daylight, with the telescope assembled and the battery connected.</p>
    <p class="soft">You pick your location, set the safe range of the tube, and let each motor make a few short moves.</p>
    <p class="small muted">Every step can be skipped and done later from Settings → Setup wizard.</p>
    <${Foot} i=${i} nextLabel="Start" skip=${false} />
  </div>`;
}

function Location({ i }) {
  const site = useStore((s) => s.settings?.site);
  return html`<div class="fields">
    <h1>Where do you observe?</h1>
    <p class="lead">Pick the nearest town. The telescope needs it to know which part of the sky is above you.</p>
    <${SiteEditor} compact=${true} />
    <${Foot} i=${i} nextDisabled=${!site} />
  </div>`;
}

// Shows the connection as it is: already on a network, joining one, or none yet.
function Wifi({ i }) {
  const [st, setSt] = useState(null);
  const [other, setOther] = useState(false);
  const [join, setJoin] = useState(null); // {ssid, since}
  const [scan, setScan] = useState(null);
  const [ssid, setSsid] = useState('');
  const [pass, setPass] = useState('');
  const w = useStore((s) => s.settings?.wifi);
  const sta = w?.sta || [];
  usePoll(async (alive) => {
    const x = await call('wifi.status');
    if (alive()) setSt(x);
  }, 1500);
  const on = st?.staConnected ? st.staSsid : null;
  const late = join && Date.now() - join.since > 30000;
  const joining = join && !late && on !== join.ssid;
  const save = async () => {
    await saveSettings({ wifi: { sta: [...sta.filter((n) => n.ssid !== ssid), { ssid, pass }].slice(-3) } });
    setJoin({ ssid, since: Date.now() });
    setOther(false);
    setPass('');
  };
  const form = st && !joining && (!on || other);
  return html`<div class="fields">
    <h1>Home WiFi (optional)</h1>
    ${on && !joining
      ? html`<p class="lead" role="status">Connected to <b>${on}</b>.</p>
        <p class="soft">At home, open <b>http://${w?.hostname || 'rockerstep'}.local</b> or <b>http://${st.staIp}</b>. In the field the telescope makes its own WiFi, “${st.apSsid}”.</p>
        ${join && on !== join.ssid && html`<p class="soft">${join.ssid} is saved too. The telescope uses the strongest network it knows.</p>`}`
      : html`<p class="lead">At home the telescope can join your WiFi, so you can use it from the house and it gets the time from the internet. In the field it makes its own WiFi.</p>`}
    ${joining && html`<p class="soft" role="status"><b>Joining ${join.ssid}…</b> This page may lose the telescope for a few seconds.</p>`}
    ${late && !on && html`<p class="f-err" role="alert">Could not join ${join.ssid}. Check the password, or move the telescope closer to the router.</p>`}
    ${form && !on && !join && sta.length > 0 && html`<p class="soft">Saved, not in range now: ${sta.map((n) => n.ssid).join(', ')}</p>`}
    ${on && !joining && !other && html`<button class="btn quiet" onClick=${() => setOther(true)}>Use another network</button>`}
    ${form && html`<div class="fields">
      <${Action} busyText="Scanning…" onClick=${async () => setScan(await scanWifi(setScan))}>Look for networks</${Action}>
      ${scan && (scan.length
        ? html`<div class="chips" style="flex-wrap:wrap">${scan.map((n) => html`<button class="chip" aria-pressed=${String(ssid === n.ssid)} onClick=${() => setSsid(n.ssid)}>${n.ssid}</button>`)}</div>`
        : html`<p class="small muted">No networks found. Type the name below, or try again closer to the router.</p>`)}
      <${Field} type="text" label="Network name" value=${ssid} onCommit=${setSsid} />
      <${Field} type="password" label="Password" value=${pass} onCommit=${setPass} autocomplete="new-password" />
      <${Action} disabled=${!ssid} onClick=${save}>Join this network</${Action}>
    </div>`}
    <${Foot} i=${i} skip=${!on} nextDisabled=${joining} />
  </div>`;
}

// One entry of wizard.encoders: is its angle known (measured, or counted from the level tube)?
const live = (e) => !!e && (e.fitted === false ? e.known : e.ok);

// The level tube is altitude 0. Without an angle sensor this is where the counting starts, every night.
export function LevelTube({ done, disabled, onDone, sensor = true }) {
  const set = async () => {
    await call('wizard.setZero', { axis: 1, angle: 0 });
    await refreshSettings();
    onDone && onDone();
  };
  return html`<div class="check-row">
    <div class="check"><span class=${'ck' + (done ? ' ok' : '')}>${done ? '✓' : ''}</span>
      <div style="flex:1"><b>Level the tube</b>
        <p class="small soft">${done
          ? sensor ? 'Level set.' : 'Level set. From now on move the telescope only with its motors.'
          : 'Lay a bubble level or a phone level app on the tube. Within half a degree is plenty.'}</p></div></div>
    <${Action} cls=${done ? '' : 'primary'} disabled=${disabled} onClick=${set}>${done ? 'Set level again' : 'Set level'}</${Action}>
  </div>`;
}

// The altitude reading as the drawing shows it: -100..260, so a tube past straight up stays past it.
const tubeAlt = (e) => (live(e) ? wrap(e.angle - 80) + 80 : NaN);

// With angle sensors, or counting motor steps.
function Encoders({ i }) {
  const axes = useStore((x) => x.settings?.axes);
  if (!axes) return html`<div class="empty">Loading settings…</div>`;
  const none = !axes[0].encoder && !axes[1].encoder;
  const choose = (v) => v !== !none && saveSettings({ axes: [{ encoder: v }, { encoder: v }] }).catch((e) => toast(e.message, { error: true }));
  return html`<div class="fields">
    <h1>Angle sensors</h1>
    <${Seg} label="Angle sensors" value=${!none} onChange=${choose} options=${[[true, 'Fitted'], [false, 'Not fitted']]} />
    ${none ? html`<${Counting} i=${i} />` : html`<${Sensors} i=${i} />`}
  </div>`;
}

function Counting({ i }) {
  const [enc] = useEncoders(300);
  return html`<div class="fields">
    <p class="lead">The telescope counts motor steps instead. GoTo and tracking work after the usual two-star alignment.</p>
    <ul class="checks soft">
      <li>Every time you switch it on: set the tube level, then align.</li>
      <li>Move it only with the motors. If you push it by hand it does not notice, and you have to set level and align again.</li>
    </ul>
    <${LevelTube} sensor=${false} done=${!!enc && live(enc[1])} disabled=${!enc} />
    <${Foot} i=${i} />
  </div>`;
}

// Angle sensors: the drawing follows the telescope; both directions are checked as the user moves it,
// then the level tube sets the altitude zero.
function Sensors({ i }) {
  const [enc, err] = useEncoders(150);
  const s = useStore((x) => x.settings);
  const start = useRef([null, null]);
  const az0 = useRef(null);
  const [res, setRes] = useState([null, null]); // per axis: 'ok' | 'reversed'
  const [fixed, setFixed] = useState([false, false]);
  const [level, setLevel] = useState(false);
  const setAt = (setter, ax, v) => setter((x) => x.map((y, k) => (k === ax ? v : y)));
  useEffect(() => {
    if (!enc) return;
    if (az0.current == null && enc[0].ok) az0.current = enc[0].angle;
    for (const ax of [0, 1]) {
      if (!enc[ax].ok) continue;
      if (start.current[ax] == null) start.current[ax] = enc[ax].angle;
      const d = wrap(enc[ax].angle - start.current[ax]);
      if (Math.abs(d) >= 5 && !res[ax]) setAt(setRes, ax, d > 0 ? 'ok' : 'reversed');
    }
  }, [enc]);
  const flip = async (ax) => {
    await saveSettings(axesPatch(ax, { encReverse: !s.axes[ax].encReverse }));
    start.current[ax] = null;
    if (ax === 0) az0.current = null;
    else setLevel(false);
    setAt(setRes, ax, null);
    setAt(setFixed, ax, true);
  };
  const names = ['Turn the base clockwise, seen from above', 'Raise the tube'];
  const mark = (state) => html`<span class=${'ck ' + (state === 'ok' ? 'ok' : state === 'reversed' ? 'bad' : '')}>${state === 'ok' ? '✓' : state ? '!' : ''}</span>`;
  const silent = enc && !enc[0].ok && !enc[1].ok;
  return html`<div class="fields">
    <p class="lead">Loosen the tension screws so the telescope moves easily by hand. The drawing follows it.</p>
    ${err && html`<p class="f-err">${err}</p>`}
    ${silent && html`<p class="soft"><b>No angle sensor answers.</b> Check the cables. If the telescope has none, choose “Not fitted” above.</p>`}
    <${DobView} az=${enc && az0.current != null ? wrap(enc[0].angle - az0.current) : 0} alt=${enc ? tubeAlt(enc[1]) : NaN} />
    <div class="gauge-nums">${[1, 0].map((ax) => html`<div>
      <b>${enc ? (enc[ax].ok ? fmtDeg(enc[ax].angle, 1) : '—') : '…'}</b>
      <span>${ax ? 'altitude' : 'azimuth'}${enc && !enc[ax].ok ? ': not answering, check its cable' : ''}</span></div>`)}</div>
    ${[1, 0].map((ax) => html`<div class="check-row">
      <div class="check">${mark(res[ax])}
        <div style="flex:1"><b>${names[ax]}</b>
          <p class="small soft">${res[ax] === 'ok' ? 'Correct.' : res[ax] === 'reversed' ? 'Reversed: the sensor counts the other way.' : fixed[ax] ? 'Direction fixed. Move it again to check.' : 'At least 5°.'}</p></div></div>
      ${res[ax] === 'reversed' && html`<${Action} cls="primary" onClick=${() => flip(ax)}>Fix the direction</${Action}>`}
    </div>`)}
    <${LevelTube} done=${level} disabled=${!enc || !enc[1].ok} onDone=${() => { start.current[1] = null; setLevel(true); }} />
    <${Foot} i=${i} />
  </div>`;
}

function Range({ i }) {
  const ax = useStore((s) => s.settings?.axes?.[1]);
  if (!ax) return html`<div class="empty">Loading settings…</div>`;
  return ax.encoder ? html`<${MeasuredRange} i=${i} />` : html`<${TypedRange} i=${i} ax=${ax} />`;
}

// Without an altitude sensor the range cannot be measured by hand: the user types both ends.
function TypedRange({ i, ax }) {
  const set = (patch) => saveSettings(axesPatch(1, { limits: true, ...patch })).catch((e) => toast(e.message, { error: true }));
  const safe = { min: ax.limitMin, max: ax.limitMax };
  const now = useStore((s) => s.st?.mount?.axes?.[1]);
  return html`<div class="fields">
    <h1>Safe range</h1>
    <p class="lead">The motors must never drive the tube into the base. Type how far they may tilt it: 0° is level, 90° is straight up.</p>
    <${DobView} alt=${now?.known ? now.enc : NaN} swept=${safe} safe=${safe} guides=${true} label="The safe range" />
    <div class="fields two">
      <${Field} label="Lowest" unit="°" value=${ax.limitMin} min=${-90} max=${Math.min(179, ax.limitMax - 5)} onCommit=${(v) => set({ limitMin: v })} />
      <${Field} label="Highest" unit="°" value=${ax.limitMax} min=${ax.limitMin + 5} max=${179} onCommit=${(v) => set({ limitMax: v })} />
    </div>
    <p class="small muted">Stay a few degrees away from the real stops. The angles count from the level you set.</p>
    <${Foot} i=${i} />
  </div>`;
}

// Safe range: the user moves the tube by hand to both ends; the motors then stay 5 % inside them.
function MeasuredRange({ i }) {
  const ax = useStore((s) => s.settings?.axes?.[1]);
  const [r, setR] = useState(null); // last wizard.range reply
  const [applied, setApplied] = useState(null); // the ends just measured
  const [err, setErr] = useState(null);
  usePoll(async (alive) => {
    const x = await call('wizard.range');
    if (alive()) setR(x);
  }, 150);
  // Leaving the step ends the capture.
  useEffect(() => () => call('wizard.range', { action: 'stop' }).catch(() => {}), []);
  const start = async () => {
    setErr(null);
    await call('mount.drives', { on: false }).catch(() => {});
    setApplied(null);
    setR(await call('wizard.range', { action: 'start' }));
  };
  // A refused range keeps measuring; the telescope's reason stays on screen.
  const apply = async () => {
    setErr(null);
    try {
      const ends = { min: r.altMin, max: r.altMax };
      await call('wizard.rangeApply', { margin: 0.05 });
      await refreshSettings();
      setApplied(ends);
    } catch (e) {
      setErr(e.message);
    }
  };
  const active = !!r?.active;
  const safe = !active && ax?.rangeMeasured ? { min: ax.limitMin, max: ax.limitMax } : null;
  const swept = active ? (r.have ? { min: r.altMin, max: r.altMax } : null) : applied || (safe && endsOf(safe));
  return html`<div class="fields">
    <h1>Safe range</h1>
    <p class="lead">The motors must never drive the tube into the base. Loosen the tension screws so the tube moves freely by hand.</p>
    ${active && html`<p class="soft"><b>Move the tube all the way down, then up as far as it can go.</b> Past straight up counts, if your telescope allows it.</p>`}
    <${DobView} alt=${r?.alt} swept=${swept} safe=${safe} guides=${true} label="The tube and its range" />
    <div class="gauge-nums">
      <div><b>${r?.alt != null ? fmtDeg(r.alt, 1) : '—'}</b><span>tube now</span></div>
      ${swept && html`<div><b>${fmtDeg(swept.min, 1)}</b><span>lowest</span></div><div><b>${fmtDeg(swept.max, 1)}</b><span>highest</span></div>`}
    </div>
    ${safe && html`<p class="center soft">Safe range: <b class="tnum">${fmtDeg(safe.min, 1)} to ${fmtDeg(safe.max, 1)}</b>. The motors stay inside it.</p>`}
    ${active && r?.have && r.azSpan < 10 && html`<p class="small muted center">Also turn the base a little, left and right.</p>`}
    ${err && html`<p class="f-err" role="alert">${err}</p>`}
    ${!active && html`<${Action} cls=${safe ? '' : 'primary'} onClick=${start}>${safe ? 'Measure again' : 'Start'}</${Action}>`}
    ${active && html`<div class="row-btns">
      <${Action} cls="primary" disabled=${!swept} onClick=${apply}>Use this range</${Action}>
      <${Action} onClick=${start}>Start again</${Action}>
    </div>`}
    <${Foot} i=${i} />
  </div>`;
}

// Motors: short guarded moves while the encoder measures the real motion (direction, gear ratio).
const STOP_WORDS = {
  stopped: 'Stopped.',
  limit: 'Stopped at the edge of the safe range.',
  runaway: 'Stopped: the axis moved further than commanded.',
  encoder: 'Stopped: the angle sensor stopped answering.',
  timeout: 'Stopped: the move took too long.',
};

// Without a sensor only the user can see which way the axis went.
const WAY = ['clockwise, seen from above', 'up'], BACK = ['anticlockwise, seen from above', 'down'];
function AskDirection({ axis, r, set }) {
  const [said, setSaid] = useState(null); // {r, ok}
  const answer = said?.r === r ? said.ok : null;
  const reverse = async () => {
    await saveSettings(axesPatch(axis, { motorReverse: !set.motorReverse }));
    setSaid({ r, ok: false });
  };
  return html`<div class="fields" role="status">
    ${r.stopReason && html`<p><b>${STOP_WORDS[r.stopReason] || 'Stopped.'}</b></p>`}
    ${answer === true ? html`<p class="soft">Direction confirmed.</p>`
      : answer === false ? html`<p class="soft">Motor direction reversed. ${axis === 1 ? 'Set the tube level again, then move it again to check.' : 'Move it again to check.'}</p>`
      : html`<p class="soft">Did it go <b>${(r.degrees > 0 ? WAY : BACK)[axis]}</b>?</p>
        <div class="row-btns"><button class="btn" onClick=${() => setSaid({ r, ok: true })}>Yes</button><${Action} onClick=${reverse}>No, reverse it</${Action}></div>`}
  </div>`;
}

function MotorResult({ axis, r, best, set }) {
  const [done, setDone] = useState({});
  if (!r && !best) return null;
  if (r && r.sensor === false) return html`<${AskDirection} axis=${axis} r=${r} set=${set} />`;
  const why = r && r.stopReason ? (r.stopReason === 'limit' && r.directionOk === false ? 'Stopped at the edge of the safe range: the motor turns the wrong way.' : STOP_WORDS[r.stopReason] || 'Stopped.') : '';
  const reverse = async () => {
    await saveSettings(axesPatch(axis, { motorReverse: !set.motorReverse }));
    setDone({ ...done, reversed: r });
  };
  const useRatio = async () => {
    await saveSettings(axesPatch(axis, { ratio: Math.round(best.ratio * 1000) / 1000 }));
    setDone({ ...done, ratio: best });
  };
  const size = best ? Math.round(Math.abs(best.expected)) : 0;
  return html`<div class="fields" role="status">
    ${why && html`<p><b>${why}</b></p>`}
    ${r && !r.moved && html`<p class="soft">The angle sensor saw no movement: the drive is loose (tension screw) or the motor is not connected.</p>`}
    ${r && r.moved && r.directionOk && !why && html`<p class="soft">It moved the right way.</p>`}
    ${r && r.moved && r.directionOk === false && (done.reversed === r
      ? html`<p class="soft">Motor direction reversed. Move it again to check.</p>`
      : html`<p class="soft">It moved the wrong way.</p><${Action} cls="primary" onClick=${reverse}>Reverse this motor</${Action}>`)}
    ${best && html`<p class="soft">Measured gear ratio <b class="tnum">${best.ratio.toFixed(2)}</b> (set: <span class="tnum">${set.ratio.toFixed(2)}</span>), from a ${size}° move.${size < 25 ? ' A 30° move measures it more precisely.' : ''}</p>`}
    ${best && (done.ratio === best || Math.abs(best.ratio - set.ratio) < 0.005
      ? html`<p class="small muted">The set ratio matches.</p>`
      : html`<${Action} onClick=${useRatio}>Use this ratio</${Action}>`)}
  </div>`;
}

const ARROWS = [['up', 1, 1, 'Up'], ['down', 1, -1, 'Down'], ['left', 0, -1, 'Anticlockwise'], ['right', 0, 1, 'Clockwise']];

function Motors({ i }) {
  const s = useStore((x) => x.settings);
  const offline = useStore((x) => x.conn.status !== 'open');
  const [enc] = useEncoders(100);
  const az0 = useRef(null);
  const [ready, setReady] = useState(false);
  const [size, setSize] = useState('half');
  const [moving, setMoving] = useState(null); // {axis, degrees, speed}
  const [stopping, setStopping] = useState(false); // STOP pressed; the result follows after the motor settles
  const [results, setResults] = useState([null, null]);
  const [best, setBest] = useState([null, null]);
  const [errs, setErrs] = useState([null, null]);
  const movingRef = useRef(null);
  movingRef.current = moving;
  const setAt = (setter, axis, v) => setter((x) => {
    const y = [...x];
    y[axis] = v;
    return y;
  });
  // While a move runs: poll its result; keep it when done.
  usePoll(async (alive) => {
    const r = await call('wizard.motorTestResult');
    const m = movingRef.current;
    if (!alive() || !m || r.running || !r.done) return;
    const res = { ...r, degrees: m.degrees, speed: m.speed };
    setAt(setResults, m.axis, res);
    // The gear ratio from the longest complete move wins (30° moves measure it best).
    if (r.moved && r.ratio) {
      setBest((x) => {
        const b = x[m.axis];
        const score = (q) => (q.stopReason ? 0 : 1000) + Math.abs(q.expected);
        const y = [...x];
        if (!b || score(res) >= score(b)) y[m.axis] = res;
        return y;
      });
    }
    setMoving(null);
    setStopping(false);
  }, stopping ? 120 : 250, !!moving);
  // Stop a running move when the page is hidden or the step is left (the telescope also stops it when
  // this page disconnects).
  useEffect(() => {
    const stopIfMoving = () => movingRef.current && call('wizard.stop').catch(() => {});
    const vis = () => document.visibilityState === 'hidden' && stopIfMoving();
    document.addEventListener('visibilitychange', vis);
    window.addEventListener('pagehide', stopIfMoving);
    return () => {
      document.removeEventListener('visibilitychange', vis);
      window.removeEventListener('pagehide', stopIfMoving);
      stopIfMoving();
    };
  }, []);
  if (!s) return html`<div class="empty">Loading settings…</div>`;
  const alt = s.axes[1];
  const altNow = enc && live(enc[1]) ? enc[1].angle : null;
  if (az0.current == null && enc && live(enc[0])) az0.current = enc[0].angle;
  const measured = (!alt.encoder || !!alt.rangeMeasured) && !!alt.limits;
  const counting = !s.axes[0].encoder || !alt.encoder;
  const safe = measured ? { min: alt.limitMin, max: alt.limitMax } : null;
  const inRange = measured && altNow != null && altNow >= alt.limitMin && altNow <= alt.limitMax;
  const altFits = (deg) => inRange && altNow + deg >= alt.limitMin && altNow + deg <= alt.limitMax;
  const small = counting ? 5 : 10; // nothing measures the move: start small
  const deg = size === 'full' ? 30 : small;
  const move = async (axis, degrees) => {
    setAt(setErrs, axis, null);
    try {
      await call('wizard.move', { axis, degrees, speed: size });
      setMoving({ axis, degrees, speed: size });
    } catch (e) {
      setAt(setErrs, axis, e.message);
    }
  };
  // The motor stops at once; the screen says so at once too, and the measurement follows.
  const stop = () => {
    if (movingRef.current) setStopping(true);
    call('wizard.stop').catch(() => {});
  };
  const busy = !ready || !!moving || offline;
  const running = !!moving && !stopping;
  const section = (axis, title) => html`<div class="motor check-row">
    <h2>${title}</h2>
    ${errs[axis] && html`<p class="f-err" role="alert">${errs[axis]}</p>`}
    ${moving?.axis === axis ? (stopping ? html`<p><b>Stopped.</b></p>` : html`<p class="soft">Moving…</p>`) : !results[axis] && !best[axis] && !errs[axis] && html`<p class="small muted">Not moved yet.</p>`}
    <${MotorResult} axis=${axis} r=${moving?.axis === axis ? null : results[axis]} best=${best[axis]} set=${s.axes[axis]} />
  </div>`;
  return html`<div class="fields">
    <h1>Motors</h1>
    <p class="lead">${counting ? 'Each motor makes a short move, and you check that the telescope goes the right way.' : 'Each motor makes a short move while the angle sensor measures it: that checks its direction and measures the gear ratio.'}</p>
    ${!ready && html`<div class="fields">
      <h2>Before the motors move</h2>
      <ul class="checks soft">
        <li>The tension screws are tight, so the motors can turn the telescope.</li>
        <li>Hands, cables and the shroud are clear of the moving parts.</li>
        ${counting && html`<li>The tube has room to move 5° both ways. If something goes wrong, press STOP.</li>`}
      </ul>
      <${Action} cls="primary" disabled=${offline} onClick=${async () => { await call('mount.drives', { on: true }); setReady(true); }}>Ready to move</${Action}>
    </div>`}
    <${DobView} az=${enc && az0.current != null ? wrap(enc[0].angle - az0.current) : 0} alt=${enc ? tubeAlt(enc[1]) : NaN}
      swept=${safe && (alt.encoder ? endsOf(safe) : safe)} safe=${safe} guides=${false} label="The telescope and its safe range" />
    ${!measured && html`<p class="soft">Measure the safe range first, so the tube cannot be driven into the base.
      <button class="btn small" onClick=${() => replace(['setup', 'range'])}>Go to Safe range</button></p>`}
    ${enc && !alt.encoder && altNow == null && html`<${LevelTube} sensor=${false} />`}
    ${measured && !inRange && altNow != null && html`<p class="soft">The tube is outside the safe range: ${alt.encoder ? 'move it by hand back between the stops' : 'level it by hand and set level again'}.</p>`}
    <div class="pad-wrap side">
      <div class=${'pad tap small' + (running ? ' active' : '')} role="group" aria-label="Move the telescope">
        ${ARROWS.map(([n, axis, dir, name]) => html`<button class=${`arrow a-${n}` + (running && moving.axis === axis && Math.sign(moving.degrees) === dir ? ' on' : '')}
          disabled=${busy || (axis === 1 && !altFits(dir * deg))} onClick=${() => move(axis, dir * deg)}
          aria-label=${`${name} ${deg}°, ${size} speed`}><${Icon} name=${n} /></button>`)}
        <${StopHub} live=${running} onStop=${stop} />
      </div>
      <${Seg} cls="v" label="Each tap moves" value=${size} onChange=${setSize}
        options=${[['half', html`<b>${small}°</b><small>half speed</small>`], ['full', html`<b>30°</b><small>full speed</small>`]]} />
    </div>
    ${section(1, 'Altitude motor')}
    ${section(0, 'Azimuth motor')}
    <${Foot} i=${i} />
  </div>`;
}

function Done({ i }) {
  const w = useStore((s) => s.settings?.wifi);
  const counting = useStore((s) => s.settings?.axes?.some((a) => !a.encoder));
  const finish = async () => {
    await saveSettings({ setupDone: true });
    go(['align']);
  };
  return html`<div class="fields">
    <h1>Setup done</h1>
    <p class="lead">Next, at night: ${counting ? 'set the tube level, ' : ''}align on two bright stars (about two minutes), then pick something from Tonight.</p>
    <p class="soft">Once, on a clear night, also do the sky calibration (More → Sky calibration): it makes GoTo precise to a few arcminutes.</p>
    ${w && html`<p class="soft">In the field, connect to the telescope’s WiFi “${w.apSsid}”${w.apPass ? '' : ' (no password yet)'}; its password can be changed in Settings → WiFi.</p>`}
    <${Action} cls="primary big wide" onClick=${finish}>Finish setup</${Action}>
    <button class="btn quiet wide" onClick=${() => replace(['setup', STEPS[i - 1]])}>Back</button>
  </div>`;
}

const VIEWS = { welcome: Welcome, location: Location, wifi: Wifi, encoders: Encoders, range: Range, motors: Motors, done: Done };

export function Wizard({ step }) {
  const i = Math.max(0, STEPS.indexOf(step || 'welcome'));
  const V = VIEWS[STEPS[i]];
  const setupDone = useStore((s) => s.settings?.setupDone);
  return html`<div class="page" style="padding-bottom:20px">
    <div style="display:flex;align-items:center;gap:8px">
      <div style="flex:1"><${Steps} n=${STEPS.length} i=${i} /></div>
      <button class="btn quiet small" onClick=${() => { sessionStorage.setItem('dob.setupLater', '1'); setupDone ? go(['more', 'settings']) : go(['find']); }}>${setupDone ? 'Close' : 'Later'}</button>
    </div>
    <${V} i=${i} />
  </div>`;
}
