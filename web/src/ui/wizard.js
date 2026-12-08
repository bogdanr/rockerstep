// First-run setup wizard (shown until setupDone). Every step can be skipped and revisited from
// Settings -> Setup wizard.
import { useEffect, useRef, useState } from 'preact/hooks';
import { html, Icon } from './html.js';
import { useStore, toast } from './store.js';
import { call } from './conn.js';
import { Action, Field, Steps, Toggle } from './kit.js';
import { go, replace } from './router.js';
import { saveSettings, refreshSettings, scanWifi } from './data.js';
import { SiteEditor } from './settings.js';
import { fmtDeg, fmtTemp } from '../lib/format.js';
import { wrap180 as wrap } from '../lib/vec.js';

const STEPS = ['welcome', 'location', 'wifi', 'hotspot', 'encoders', 'zero', 'motors', 'limits', 'leds', 'sensors', 'done'];

function Foot({ i, next, skip = true, nextLabel = 'Next', nextDisabled }) {
  return html`<div class="step-foot">
    ${i > 0 && html`<button class="btn" onClick=${() => replace(['setup', STEPS[i - 1]])}>Back</button>`}
    ${skip && i < STEPS.length - 1 && html`<button class="btn quiet" onClick=${() => replace(['setup', STEPS[i + 1]])}>Skip</button>`}
    <button class="btn primary" disabled=${nextDisabled} onClick=${next || (() => replace(['setup', STEPS[i + 1]]))}>${nextLabel}</button>
  </div>`;
}

// Live encoder angles, polled while the step is open.
function useEncoders(on = true) {
  const [enc, setEnc] = useState(null);
  const [err, setErr] = useState(null);
  useEffect(() => {
    if (!on) return;
    let alive = true;
    const poll = async () => {
      try {
        const r = await call('wizard.encoders');
        if (alive) {
          setEnc(r);
          setErr(null);
        }
      } catch (e) {
        if (alive) setErr(e.message);
      }
    };
    poll();
    const id = setInterval(poll, 300);
    return () => {
      alive = false;
      clearInterval(id);
    };
  }, [on]);
  return [enc, err];
}

function Welcome({ i }) {
  return html`<div class="fields">
    <h1>Welcome</h1>
    <p class="lead">A few checks so the telescope knows where it is and how it moves. About 10 minutes, best done in daylight with the telescope assembled and the battery connected.</p>
    <ul class="soft" style="padding-left:20px;margin:0">
      <li>your location (no internet needed)</li><li>WiFi at home (optional) and the telescope’s hotspot</li>
      <li>the angle sensors (encoders) and the motors</li><li>the safe altitude range, the LED radar and the sensors</li>
    </ul>
    <p class="small muted">You can skip any step and come back later from Settings → Setup wizard.</p>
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

function Wifi({ i }) {
  const [scan, setScan] = useState(null);
  const [ssid, setSsid] = useState('');
  const [pass, setPass] = useState('');
  const sta = useStore((s) => s.settings?.wifi?.sta || []);
  return html`<div class="fields">
    <h1>Home WiFi (optional)</h1>
    <p class="lead">At home the telescope can join your WiFi, so you can use it from the house and it gets the time from the internet. In the field it always makes its own hotspot.</p>
    ${sta.length > 0 && html`<p class="soft">Saved: ${sta.map((n) => n.ssid).join(', ')}</p>`}
    <${Action} busyText="Scanning…" onClick=${async () => setScan(await scanWifi(setScan))}>Look for networks</${Action}>
    ${scan && (scan.length
      ? html`<div class="chips" style="flex-wrap:wrap">${scan.map((n) => html`<button class="chip" aria-pressed=${String(ssid === n.ssid)} onClick=${() => setSsid(n.ssid)}>${n.ssid}</button>`)}</div>`
      : html`<p class="small muted">No networks found. Type the name below, or try again closer to the router.</p>`)}
    <${Field} type="text" label="Network name" value=${ssid} onCommit=${setSsid} />
    <${Field} type="password" label="Password" value=${pass} onCommit=${setPass} autocomplete="new-password" />
    <${Action} disabled=${!ssid} onClick=${async () => { await saveSettings({ wifi: { sta: [...sta.filter((n) => n.ssid !== ssid), { ssid, pass }].slice(-3) } }); toast('Home WiFi saved'); }}>Save this network</${Action}>
    <${Foot} i=${i} />
  </div>`;
}

function Hotspot({ i }) {
  const w = useStore((s) => s.settings?.wifi);
  const [name, setName] = useState(null);
  const [pass, setPass] = useState('');
  return html`<div class="fields">
    <h1>The telescope’s hotspot</h1>
    <p class="lead">In the field your phone connects to this WiFi. Give it a password so nobody else can move your telescope.</p>
    <${Field} type="text" label="Hotspot name" value=${name ?? w?.apSsid ?? ''} onCommit=${setName} />
    <${Field} type="password" label="New password (8-63 characters)" value=${pass} onCommit=${setPass} autocomplete="new-password" help=${w?.apPass ? 'A password is set. Leave empty to keep it.' : 'No password yet.'} />
    <p class="small muted">If your phone is connected through the hotspot now, it will lose the connection when you save: reconnect with the new name and password.</p>
    <${Action} disabled=${!(name && name !== w?.apSsid) && !pass} onClick=${async () => {
      const patch = { wifi: {} };
      if (name && name !== w?.apSsid) patch.wifi.apSsid = name;
      if (pass) {
        if (pass.length < 8) throw new Error('The password needs at least 8 characters.');
        patch.wifi.apPass = pass;
      }
      await saveSettings(patch);
      toast('Hotspot saved');
    }}>Save</${Action}>
    <${Foot} i=${i} />
  </div>`;
}

// Encoders: move the tube, check that the numbers go the right way.
function Encoders({ i }) {
  const [enc, err] = useEncoders();
  const s = useStore((x) => x.settings);
  const start = useRef(null);
  const [res, setRes] = useState([null, null]); // per axis: 'ok' | 'reversed'
  const [axis, setAxis] = useState(1);
  useEffect(() => {
    if (!enc) return;
    if (!start.current) start.current = enc.map((e) => e.angle);
    const d = wrap(enc[axis].angle - start.current[axis]);
    if (Math.abs(d) > 4 && !res[axis]) {
      const r = [...res];
      r[axis] = d > 0 ? 'ok' : 'reversed';
      setRes(r);
    }
  }, [enc]);
  const flip = async (ax) => {
    const axes = [{}, {}];
    axes[ax] = { encReverse: !s.axes[ax].encReverse };
    await saveSettings({ axes });
    const r = [...res];
    r[ax] = 'ok';
    setRes(r);
    start.current = null;
  };
  const again = (ax) => {
    const r = [...res];
    r[ax] = null;
    setRes(r);
    start.current = null;
    setAxis(ax);
  };
  const names = ['Turn the telescope clockwise, seen from above (north → east)', 'Raise the tube (point it higher)'];
  return html`<div class="fields">
    <h1>Angle sensors</h1>
    <p class="lead">The encoders measure where the tube points. Loosen the tension screws (or free the drives) so it moves easily by hand.</p>
    ${err && html`<p class="f-err">${err}</p>`}
    <div class="livebox">${[0, 1].map((ax) => html`<div>
      <b>${enc ? (enc[ax].ok ? fmtDeg(enc[ax].angle, 1) : '—') : '…'}</b>
      <span>${ax ? 'altitude' : 'azimuth'}${enc && !enc[ax].ok ? ': not responding, check its cable' : ''}</span></div>`)}</div>
    ${[1, 0].map((ax) => html`<div class="card">
      <div class="check"><span class=${'ck ' + (res[ax] === 'ok' ? 'ok' : res[ax] === 'reversed' ? 'bad' : '')}>${res[ax] === 'ok' ? '✓' : res[ax] ? '!' : ax === 1 ? '1' : '2'}</span>
        <div style="flex:1"><b>${names[ax]}</b>
          <p class="small soft">${res[ax] === 'ok' ? 'The number went up: correct.' : res[ax] === 'reversed' ? 'The number went down: the direction is reversed.' : `Move it by at least 5° and watch the ${ax ? 'altitude' : 'azimuth'} number.`}</p></div></div>
      ${res[ax] === 'reversed' && html`<${Action} cls="primary" onClick=${() => flip(ax)}>Fix the direction</${Action}>`}
      ${res[ax] && html`<button class="btn quiet small" onClick=${() => again(ax)}>Test again</button>`}
      ${!res[ax] && axis !== ax && html`<button class="btn small" onClick=${() => again(ax)}>Test this one</button>`}
    </div>`)}
    <${Foot} i=${i} />
  </div>`;
}

function Zero({ i }) {
  const [enc] = useEncoders();
  const [done, setDone] = useState(false);
  return html`<div class="fields">
    <h1>Altitude zero</h1>
    <p class="lead">Lay a bubble level (or a phone level app) on the tube and move the tube until it is exactly level (horizontal). Then tap the button.</p>
    <div class="livebox"><div><b>${enc && enc[1].ok ? fmtDeg(enc[1].angle, 2) : '—'}</b><span>altitude now</span></div>
      <div><b>${done ? '✓' : '…'}</b><span>${done ? 'zero set' : 'not set yet'}</span></div></div>
    <${Action} cls="primary big wide" onClick=${async () => { await call('wizard.setZero', { axis: 1, angle: 0 }); await refreshSettings(); setDone(true); toast('Altitude zero set'); }}>The tube is level</${Action}>
    <p class="small muted">Within half a degree is plenty: a three-star alignment refines it. Setting the zero clears tonight’s alignment.</p>
    <${Foot} i=${i} />
  </div>`;
}

function MotorTest({ ax }) {
  const s = useStore((x) => x.settings);
  const [state, setState] = useState(null); // {running} | result
  const [err, setErr] = useState(null);
  const run = async () => {
    setErr(null);
    setState({ running: true });
    try {
      await call('wizard.motorTest', { axis: ax, degrees: 10, speed: 1 });
      for (let k = 0; k < 120; k++) {
        await new Promise((r) => setTimeout(r, 300));
        const r = await call('wizard.motorTestResult');
        if (r.done && !r.running) {
          setState(r);
          return;
        }
      }
      throw new Error('The test did not finish.');
    } catch (e) {
      setErr(e.message);
      setState(null);
    }
  };
  const apply = async () => {
    const axes = [{}, {}];
    const a = s.axes[ax];
    if (state.directionOk === false) axes[ax].motorReverse = !a.motorReverse;
    if (state.ratio) axes[ax].ratio = Math.round(state.ratio * 1000) / 1000;
    await saveSettings({ axes });
    toast('Saved');
    setState({ ...state, applied: true });
  };
  const r = state && !state.running ? state : null;
  return html`<div class="card">
    <h3>${ax ? 'Altitude motor' : 'Azimuth motor'}</h3>
    <p class="small soft">${ax ? 'The tube will move up by 10°.' : 'The telescope will turn by 10°.'} Tighten that drive’s tension screw first and keep hands and cables clear.</p>
    <${Action} disabled=${state?.running} busyText="Moving…" onClick=${run}>${r ? 'Run again' : 'Run the test'}</${Action}>
    ${state?.running && html`<p class="soft">Moving… watch the telescope.</p>`}
    ${err && html`<p class="f-err">${err}</p>`}
    ${r && !r.moved && html`<div class="warn-box"><b>The encoder did not see any movement.</b><p class="small soft">The drive is loose (tension screw) or the motor is not connected.</p></div>`}
    ${r && r.moved && html`<div class="fields">
      <div class="check"><span class=${'ck ' + (r.directionOk ? 'ok' : 'bad')}>${r.directionOk ? '✓' : '!'}</span><p>${r.directionOk ? 'It moved the right way.' : 'It moved the wrong way: the motor direction will be reversed.'}</p></div>
      <div class="check"><span class="ck ok">✓</span><p>Measured gear ratio <b class="tnum">${r.ratio?.toFixed(2)}</b> (set: ${s.axes[ax].ratio.toFixed(2)}). The encoder moved ${fmtDeg(r.encDelta, 2)} for ${fmtDeg(r.expected, 2)} of motor.</p></div>
      ${!r.applied ? html`<${Action} cls="primary" onClick=${apply}>Use these values</${Action}>` : html`<p class="soft">Saved.</p>`}
    </div>`}
  </div>`;
}

function Motors({ i }) {
  return html`<div class="fields">
    <h1>Motors</h1>
    <p class="lead">Each motor turns a little while the encoder measures the real movement. That checks the direction and measures the exact gear ratio.</p>
    <${MotorTest} ax=${0} />
    <${MotorTest} ax=${1} />
    <${Foot} i=${i} />
  </div>`;
}

function Limits({ i }) {
  const [enc] = useEncoders();
  const ax = useStore((s) => s.settings?.axes?.[1]);
  return html`<div class="fields">
    <h1>Safe altitude range</h1>
    <p class="lead">So the telescope never drives the tube into the ground board or past straight up.</p>
    <div class="livebox"><div><b>${enc && enc[1].ok ? fmtDeg(enc[1].angle, 1) : '—'}</b><span>altitude now</span></div>
      <div><b class="tnum" style="font-size:20px">${ax ? `${fmtDeg(ax.limitMin, 0)} … ${fmtDeg(ax.limitMax, 0)}` : '—'}</b><span>${ax?.limits ? 'limits on' : 'limits off'}</span></div></div>
    <div class="card"><p>1. Move the tube down to the lowest safe position.</p>
      <${Action} onClick=${async () => { await call('wizard.setLimit', { which: 'min' }); await refreshSettings(); toast('Lowest position set'); }}>Lowest is here</${Action}></div>
    <div class="card"><p>2. Move it to the highest position you want (usually straight up).</p>
      <${Action} onClick=${async () => { await call('wizard.setLimit', { which: 'max' }); await refreshSettings(); toast('Highest position set'); }}>Highest is here</${Action}></div>
    <${Foot} i=${i} />
  </div>`;
}

function Leds({ i }) {
  const l = useStore((s) => s.settings?.leds);
  const set = (p) => saveSettings({ leds: p }).then(() => call('leds.test', { seconds: 20 }));
  const grid = [];
  for (let y = 0; y < 8; y++) for (let x = 0; x < 8; x++) grid.push((x === 7 && (y === 3 || y === 4)) || (y === 0 && (x === 3 || x === 4)));
  return html`<div class="fields">
    <h1>LED radar</h1>
    <p class="lead">The 8×8 red LEDs on the rocker box show which way to push. Start the test and look at the panel from the eyepiece side.</p>
    <div style="display:flex;gap:16px;align-items:center">
      <div class="ledgrid" aria-label="Expected pattern">${grid.map((on) => html`<i class=${on ? 'on' : ''}></i>`)}</div>
      <p class="small soft">Expected: two bright LEDs at the <b>right</b> edge (= turn right) and two at the <b>top</b> (= up).</p>
    </div>
    <${Action} cls="primary" onClick=${() => call('leds.test', { seconds: 20 })}>Show the test pattern</${Action}>
    ${l && html`<div class="card fields">
      <p class="small soft">If they are elsewhere, adjust until they match:</p>
      <div class="row-btns"><button class="btn small" onClick=${() => set({ rotation: (l.rotation + 90) % 360 })}>Rotate 90° (now ${l.rotation}°)</button></div>
      <${Toggle} label="Mirror left-right" on=${l.flipX} onChange=${(v) => set({ flipX: v })} />
      <${Toggle} label="Mirror up-down" on=${l.flipY} onChange=${(v) => set({ flipY: v })} />
      <${Toggle} label="Zig-zag wiring" help="Try this if the dots look scrambled" on=${l.serpentine} onChange=${(v) => set({ serpentine: v })} />
    </div>`}
    <${Foot} i=${i} />
  </div>`;
}

function Sensors({ i }) {
  const s = useStore((x) => ({ env: x.st?.env || {}, pw: x.st?.power || {} }));
  const row = (ok, title, text) => html`<div class="check"><span class=${'ck ' + (ok ? 'ok' : 'bad')}>${ok ? '✓' : '!'}</span><div><b>${title}</b><p class="small soft">${text}</p></div></div>`;
  return html`<div class="fields">
    <h1>Sensors</h1>
    ${row(s.env.mirror != null, 'Mirror temperature', s.env.mirror != null ? fmtTemp(s.env.mirror) : 'Not found: the fan will simply run for a while after power-on.')}
    ${row(s.env.air != null, 'Air temperature and humidity', s.env.air != null ? `${fmtTemp(s.env.air)}, ${Math.round(s.env.rh)}%` : 'Not found: the dew heater cannot work automatically.')}
    ${row(s.pw.v != null, 'Battery', s.pw.v != null ? `${s.pw.v.toFixed(1)} V, ${s.pw.pct}%` : 'No voltage reading.')}
    <p class="small muted">Readings refresh every second. You can calibrate them later in Settings.</p>
    <${Foot} i=${i} nextLabel="Finish" />
  </div>`;
}

function Done({ i }) {
  const finish = async () => {
    await saveSettings({ setupDone: true });
    go(['align']);
  };
  return html`<div class="fields">
    <h1>All set</h1>
    <p class="lead">Next, at night: align on two bright stars (about two minutes), then pick something from Tonight.</p>
    <p class="soft">Once, on a clear night, also do the sky calibration (More → Sky calibration): it makes GoTo precise to a few arcminutes.</p>
    <${Action} cls="primary big wide" onClick=${finish}>Finish setup</${Action}>
    <button class="btn quiet wide" onClick=${() => replace(['setup', STEPS[i - 1]])}>Back</button>
  </div>`;
}

const VIEWS = { welcome: Welcome, location: Location, wifi: Wifi, hotspot: Hotspot, encoders: Encoders, zero: Zero, motors: Motors, limits: Limits, leds: Leds, sensors: Sensors, done: Done };

export function Wizard({ step }) {
  const i = Math.max(0, STEPS.indexOf(step || 'welcome'));
  const V = VIEWS[STEPS[i]];
  const setupDone = useStore((s) => s.settings?.setupDone);
  return html`<div class="page" style="padding-bottom:20px">
    <div style="display:flex;align-items:center;gap:8px">
      <div style="flex:1"><${Steps} n=${STEPS.length} i=${i} /></div>
      <button class="btn quiet small" onClick=${() => { sessionStorage.setItem('dob.setupLater', '1'); setupDone ? go(['more', 'settings']) : go(['find']); }}><${Icon} name="close" size="18" />${setupDone ? 'Close' : 'Later'}</button>
    </div>
    <${V} i=${i} />
  </div>`;
}

