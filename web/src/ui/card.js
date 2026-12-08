// Object card: what it is, where it is, what it looks like, and Go / Guide me / list / logbook.
import { useMemo, useState } from 'preact/hooks';
import { html, Icon } from './html.js';
import { store, useStore, useTick, toast } from './store.js';
import { call } from './conn.js';
import { Action, Sheet, SkyDot } from './kit.js';
import { closeOverlay, openOverlay, go } from './router.js';
import { useSite, useHorizon, saveUser, eyepieceOf } from './data.js';
import { resolveKey, positionNow, positionFn, riseTransitSet, skyArgs } from './objects.js';
import { fmtMag, fmtSize, fmtRA, fmtDec, fmtTime, fmtDeg, skyPlace, fmtAngle, fmtDate, compassWord } from '../lib/format.js';
import { conName } from '../lib/names.js';
import { sepRaDec } from '../lib/vec.js';
import { bodyInfo } from '../lib/sky.js';
import { nextAbove } from '../lib/horizon.js';

export async function appendLog(entry) {
  const log = Array.isArray(store.user.log) ? store.user.log : [];
  const next = [...log, entry];
  try {
    await saveUser('log', next);
  } catch (e) {
    if (e.code !== 'TOO_BIG') throw e;
    // Move the older half into an archive key (log1, log2, ...) and keep going.
    const keys = await call('user.list');
    let n = 1;
    while (keys.includes(`log${n}`)) n++;
    const half = Math.ceil(next.length / 2);
    await call('user.set', { key: `log${n}`, value: next.slice(0, half) });
    await saveUser('log', next.slice(half));
  }
}

export async function toggleInList(key) {
  const lists = store.user.lists && Array.isArray(store.user.lists.lists) ? store.user.lists : { lists: [{ name: 'My list', items: [] }] };
  const l = lists.lists[0] || { name: 'My list', items: [] };
  const has = l.items.includes(key);
  const items = has ? l.items.filter((k) => k !== key) : [...l.items, key];
  await saveUser('lists', { lists: [{ ...l, items }, ...lists.lists.slice(1)] });
  toast(has ? 'Removed from your list' : 'Added to your list');
}

function SeenForm({ obj, onDone }) {
  const [note, setNote] = useState('');
  const ep = eyepieceOf(store);
  return html`<div class="card">
    <h3>I saw it</h3>
    <label class="field"><span class="f-label">What did it look like? (optional)</span>
      <span class="input-wrap"><input value=${note} onInput=${(e) => setNote(e.target.value)} placeholder="e.g. faint glow, spiral arms with averted vision" maxlength="200" /></span></label>
    <div class="row-btns">
      <button class="btn" onClick=${onDone}>Cancel</button>
      <${Action} cls="primary" onClick=${async () => {
        await appendLog({ key: obj.key, title: obj.title, t: Date.now(), note: note.trim(), eyepiece: ep.name });
        toast(`${obj.title} is in your logbook`);
        onDone();
      }}>Save</${Action}>
    </div>
  </div>`;
}

export function ObjectCard({ objKey }) {
  const cat = useStore((s) => s.cat);
  const site = useSite();
  const horizon = useHorizon();
  const tick = useTick(5000);
  const live = useStore((s) => {
    const mt = s.st?.mount;
    return { aligned: !!mt?.aligned, az: mt?.az, alt: mt?.alt, target: mt?.target, state: mt?.state, slewing: mt?.slewing, conn: s.conn.status };
  });
  const { inList, seenAt } = useStore((s) => ({
    inList: !!s.user.lists?.lists?.[0]?.items?.includes(objKey),
    seenAt: (Array.isArray(s.user.log) ? s.user.log : []).filter((e) => e.key === objKey).map((e) => e.t).pop(),
  }));
  const [seenForm, setSeenForm] = useState(false);
  const obj = useMemo(() => resolveKey(cat, objKey, Date.now(), site), [cat, objKey, site, Math.floor(tick / 60000)]);
  // When it is next above your horizon (now, if it is up), and whether your recorded horizon
  // (trees, roofs) is what hides it until then.
  const clear = useMemo(() => {
    const fn = positionFn(obj, site);
    const t = fn ? nextAbove(fn, horizon, Date.now()) : null;
    return { t, yours: t != null && horizon(fn(t).az) > 0.25 };
  }, [obj, site, horizon]);
  const close = () => closeOverlay('o');
  if (!obj) {
    return html`<${Sheet} onClose=${close}><div class="empty">${cat ? 'Unknown object.' : 'Loading the catalogue…'}</div></${Sheet}>`;
  }
  const pos = site ? positionNow(obj, site, tick) : null;
  const rts = site ? riseTransitSet(obj, site, tick) : null;
  const hz = pos ? horizon(pos.az) : 0;
  const up = pos && pos.alt > hz;
  const isSun = obj.kind === 'sun';
  let sunWarn = false;
  if (site && !isSun && pos) {
    const sun = bodyInfo('Sun', tick, site);
    if (sun.alt > -3 && sepRaDec(sun.ra, sun.dec, pos.ra, pos.dec) < 25) sunWarn = true;
  }
  const isTarget = live.target && obj.title && live.target.name && live.target.name.startsWith(obj.title);
  const doGo = async () => {
    await call('mount.goto', skyArgs(obj, site));
    if (obj.kind === 'moon') await call('mount.trackRate', { rate: 'lunar' }).catch(() => {});
    else if (store.st?.mount?.rate && store.st.mount.rate !== 'sidereal') await call('mount.trackRate', { rate: 'sidereal' }).catch(() => {});
    toast(`Going to ${obj.title}`);
  };
  const doGuide = async () => {
    await call('mount.target', { ...skyArgs(obj, site), radar: true });
    openOverlay('radar');
  };
  const where = pos
    ? (pos.alt < 0 ? 'Below the horizon' : up ? cap(skyPlace(pos.az, pos.alt)) : `Behind your horizon (${compassWord(pos.az)})`)
    : '';
  // Rise times of things that are not up are on the button below.
  const times = [];
  if (rts && up) {
    const soon = (t) => t && t > tick && t - tick < 18 * 3600000;
    if (soon(rts.transit) && rts.transit - tick > 20 * 60000) times.push(`highest ${fmtTime(rts.transit)}${rts.maxAlt != null ? ` (${Math.round(rts.maxAlt)}°)` : ''}`);
    if (rts.circumpolar) times.push('never sets here');
    else if (soon(rts.set)) times.push(`sets ${fmtTime(rts.set)}`);
  }
  // The main button: Go when it can go there, otherwise why not (no GoTo into the ground or the Sun).
  const offline = live.conn !== 'open';
  let primary = null;
  if (!isSun) {
    if (!pos) primary = html`<button class="btn primary big go info" disabled>Set your location to use Go</button>`;
    else if (!up) primary = html`<button class="btn primary big go info" disabled><${Icon} name="horizon" />${notUpWords(pos, clear, rts, !!obj.body)}</button>`;
    else if (sunWarn) primary = html`<button class="btn primary big go info" disabled><${Icon} name="sun" />Too close to the Sun</button>`;
    else if (!live.aligned && !offline) primary = html`<button class="btn primary big go" onClick=${() => { close(); setTimeout(() => go(['align']), 60); }}><${Icon} name="align" />Align first, then Go</button>`;
    else primary = html`<${Action} cls="primary big go" icon="target" disabled=${offline} onClick=${doGo}>Go to ${obj.title}</${Action}>`;
  }
  const canGuide = !isSun && up && !sunWarn;
  const facts = [
    obj.mag != null && [fmtMag(obj.mag).replace('mag ', ''), 'magnitude'],
    obj.size ? [obj.kind === 'planet' || obj.kind === 'moon' || obj.kind === 'sun' ? fmtSize(obj.size) : fmtSize(obj.size, obj.sizeMin), 'size'] : null,
    obj.con && [conName(obj.con), 'constellation'],
    obj.ra != null && [fmtRA(pos?.ra ?? obj.ra, { seconds: false }), 'RA (J2000)'],
    obj.dec != null && [fmtDec(pos?.dec ?? obj.dec, { seconds: false }), 'Dec (J2000)'],
    pos && [`${fmtDeg(pos.az, 0)}`, 'azimuth'],
  ].filter(Boolean);
  return html`<${Sheet} onClose=${close} label=${obj.title}>
    <div class="obj-card" style="display:flex;flex-direction:column;gap:14px">
      <div class="sheet-head">
        <div class="grow">
          <h1>${obj.title}</h1>
          ${(obj.name || (obj.ids && obj.ids.length > 1)) && html`<p class="names">${[...(obj.names || []).slice(0, 2), ...(obj.ids || []).filter((x) => x !== obj.title)].filter(Boolean).join(' · ')}</p>`}
        </div>
        <button class="icon-btn" onClick=${close} aria-label="Close"><${Icon} name="close" /></button>
      </div>
      <div>
        <p class="type-line">${cap(obj.typeText)}${obj.con ? ` in ${conName(obj.con)}` : ''}${obj.rating === 3 ? ' · a must-see' : obj.rating === 2 ? ' · a showpiece' : ''}</p>
        ${obj.typeHelp && html`<p class="small muted">${obj.typeHelp}</p>`}
      </div>
      ${isSun && html`<div class="warn-box"><b>Never point the telescope at the Sun.</b><p class="soft small">Without a certified solar filter over the front of the tube, sunlight through the telescope or finder blinds instantly and permanently. Go is disabled.</p></div>`}
      ${pos && html`<div class="where">
        <${SkyDot} az=${pos.az} alt=${pos.alt} size=${84} scope=${live.aligned ? { az: live.az, alt: live.alt } : null} horizon=${horizon.points?.length || horizon.flat ? horizon : null} />
        <div class="w-text"><b>${where}</b><span>${pos.alt >= 0 ? `${Math.round(pos.alt)}° up` : ''}${times.length ? `${pos.alt >= 0 ? ' · ' : ''}${times.join(' · ')}` : ''}</span></div>
      </div>`}
      <p class="note">${obj.note}</p>
      <div class="facts">${facts.map(([v, k]) => html`<div class="fact"><b>${v}</b><span>${k}</span></div>`)}</div>
      ${sunWarn && html`<div class="warn-box"><b>Close to the Sun.</b><p class="soft small">Wait until the Sun has set: the telescope could sweep across it.</p></div>`}
      ${isTarget && live.target.dist != null && html`<div class="card center">
        ${live.slewing ? html`<b>Moving… ${fmtAngle(live.target.dist)} to go</b>` : live.target.inField ? html`<b>In the eyepiece${live.state === 'tracking' ? ', tracking' : ''}.</b>` : html`<b>${fmtAngle(live.target.dist)} from the target</b>`}
      </div>`}
      <div class="actions">
        ${primary}
        ${canGuide && html`<${Action} icon="radar" disabled=${offline || !live.aligned} onClick=${doGuide}>Guide me</${Action}>`}
        <button class="btn" onClick=${() => { close(); setTimeout(() => go(['chart'], { c: obj.key }), 60); }}><${Icon} name="chart" />On the chart</button>
        <${Action} icon=${inList ? 'check' : 'plus'} onClick=${() => toggleInList(obj.key)}>${inList ? 'In my list' : 'Add to my list'}</${Action}>
        ${!isSun && html`<button class="btn" onClick=${() => setSeenForm(true)}><${Icon} name="eye" />${seenAt ? 'Seen again' : 'I saw it'}</button>`}
      </div>
      ${seenAt && html`<p class="small muted">In your logbook: seen ${fmtDate(seenAt)}.</p>`}
      ${seenForm && html`<${SeenForm} obj=${obj} onDone=${() => setSeenForm(false)} />`}
      ${!live.aligned && canGuide && html`<p class="small muted">Go and Guide me need the telescope to be aligned on the sky (Align tab, about 2 minutes).</p>`}
    </div>
  </${Sheet}>`;
}

const cap = (s) => (s ? s.charAt(0).toUpperCase() + s.slice(1) : s);

// "Below the horizon · rises 02:37", "... · visible from 04:56" (when your recorded horizon hides it
// until then), "Behind your horizon · visible from 23:10", "... · never rises here".
function notUpWords(pos, clear, rts, moving) {
  const below = pos.alt < 0;
  const head = below ? 'Below the horizon' : 'Behind your horizon';
  if (clear.t) return `${head} · ${below && !clear.yours ? 'rises' : 'visible from'} ${fmtTime(clear.t)}`;
  if (below && rts?.never) return `${head} · never rises here`;
  return `${head} · ${moving ? 'not up in the next day' : 'stays behind your horizon'}`;
}
