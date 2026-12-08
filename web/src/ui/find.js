// Find: search, Tonight's best, observing lists and the logbook.
import { useMemo, useState, useRef, useEffect } from 'preact/hooks';
import { html, Icon } from './html.js';
import { store, useStore, useTick } from './store.js';
import { useSkyContext, useSite, useHorizon, loadCatalogs } from './data.js';
import { Chips, SkyDot } from './kit.js';
import { openOverlay, go } from './router.js';
import { rankTonight, FILTERS } from '../lib/tonight.js';
import { search, describeRef } from '../lib/search.js';
import { keyOfRef, resolveKey, positionNow, riseTransitSet } from './objects.js';
import { makeFrame, frameAltAz } from '../lib/coords.js';
import { bodyInfo } from '../lib/sky.js';
import { fmtMag, fmtSize, fmtTime, skyPlace, fmtDate } from '../lib/format.js';
import { conName } from '../lib/names.js';

export function ObjRow({ it, horizon }) {
  const alt = it.alt;
  const below = alt == null || alt < (horizon ? horizon(it.az) : 0);
  const meta = [it.typeText, it.mag != null ? fmtMag(it.mag) : '', it.size ? fmtSize(it.size) : '', it.sep ? `${it.sep}″ apart` : '']
    .filter(Boolean).join(' · ');
  return html`<button class=${'obj' + (below ? ' dim' : '')} onClick=${() => openOverlay('o', it.key)}>
    <${SkyDot} az=${it.az} alt=${alt} />
    <span class="o-body">
      <span class="o-title"><b>${it.title}</b><span class="o-name">${it.name || ''}</span>
        ${it.seen && html`<span class="seen-mark" title="In your logbook">seen</span>`}
        ${alt != null && alt >= 0 && html`<span class="o-alt">${Math.round(alt)}°</span>`}</span>
      <span class="o-meta" style="display:block">${meta}</span>
      <span class="o-meta" style="display:block">${it.place}${it.best ? ` · ${it.best.text}` : ''}</span>
      ${it.note && html`<span class="o-note">${it.note}</span>`}
    </span>
  </button>`;
}

function SkySummary({ ctx }) {
  if (!ctx) return null;
  const n = ctx.night;
  const parts = [];
  if (ctx.sun.alt > -6) parts.push(`Daylight or twilight now${n.astro?.dusk ? `; dark from ${fmtTime(n.astro.dusk)}` : ''}`);
  else if (ctx.sun.alt > -18) parts.push(`Twilight; fully dark ${n.astro?.dusk && n.astro.dusk > ctx.ms ? `from ${fmtTime(n.astro.dusk)}` : 'soon'}`);
  else parts.push(`Dark until ${n.astro?.dawn ? fmtTime(n.astro.dawn) : 'dawn'}`);
  const moonUp = ctx.moon.alt > 0;
  parts.push(`Moon ${Math.round(ctx.phase.illum * 100)}% lit, ${moonUp ? (ctx.phase.illum > 0.4 ? 'up: faint galaxies will suffer' : 'up') : 'down'}`);
  return html`<p class="sky-summary">${parts.join(' · ')}</p>`;
}

function TimeStep({ offset, setOffset, ms }) {
  return html`<div class="time-step">
    <button class="icon-btn" aria-label="Earlier" disabled=${offset <= 0} onClick=${() => setOffset(Math.max(0, offset - 1))}><${Icon} name="back" /></button>
    <b>${offset === 0 ? 'Now' : `At ${fmtTime(ms)}`}</b>
    <button class="icon-btn" aria-label="Later" disabled=${offset >= 12} onClick=${() => setOffset(offset + 1)}><${Icon} name="chev" /></button>
  </div>`;
}

function Tonight({ cat, site }) {
  const [filter, setFilter] = useState(() => sessionStorage.getItem('dob.filter') || 'all');
  const [offset, setOffset] = useState(0);
  const [limit, setLimit] = useState(50);
  const tick = useTick(60000);
  const ms = Math.floor(tick / 60000) * 60000 + offset * 3600000;
  const ctx = useSkyContext(ms);
  const horizon = useHorizon();
  const list = useMemo(() => (ctx ? rankTonight(cat, ctx, { filter, limit }) : []), [cat, ctx, filter, limit]);
  useEffect(() => sessionStorage.setItem('dob.filter', filter), [filter]);
  return html`<div>
    <div class="find-head" style="position:static;padding-top:0">
      <div style="display:flex;align-items:center;justify-content:space-between;gap:8px">
        <${SkySummary} ctx=${ctx} />
        <${TimeStep} offset=${offset} setOffset=${setOffset} ms=${ms} />
      </div>
      <${Chips} value=${filter} options=${FILTERS} onChange=${(f) => { setFilter(f); setLimit(50); }} />
    </div>
    <div class="obj-list">
      ${list.length === 0 && html`<div class="empty">Nothing of this kind is well placed${offset ? ' then' : ' now'}. Try another filter or a later time.</div>`}
      ${list.map((it) => html`<${ObjRow} key=${it.key} it=${it} horizon=${horizon} />`)}
      ${list.length >= limit && html`<div class="center" style="padding:14px"><button class="btn" onClick=${() => setLimit(limit + 50)}>Show more</button></div>`}
    </div>
  </div>`;
}

function SearchResults({ cat, site, query }) {
  const horizon = useHorizon();
  const res = useMemo(() => search(cat.index, query, { limit: 40 }), [cat, query]);
  const now = Date.now();
  const frame = useMemo(() => (site ? makeFrame(now, site.lat, site.lon) : null), [site, Math.floor(now / 60000)]);
  const rows = res.map((r) => {
    const key = keyOfRef(r.ref);
    const d = describeRef(cat.index, r.ref);
    let alt = null, az = null, extra = '';
    if (site) {
      if (r.ref.kind === 'dso' || r.ref.kind === 'star') {
        const ra = r.ref.kind === 'dso' ? r.ref.o.ra : cat.stars.ra[r.ref.i];
        const dec = r.ref.kind === 'dso' ? r.ref.o.dec : cat.stars.dec[r.ref.i];
        ({ az, alt } = frameAltAz(frame, ra, dec));
      } else if (r.ref.body) {
        const b = bodyInfo(r.ref.body, now, site, frame);
        az = b.az;
        alt = b.alt;
      } else if (r.ref.kind === 'con') {
        const l = cat.lines.labels.find((x) => x.con === r.ref.con);
        if (l) ({ az, alt } = frameAltAz(frame, l.ra, l.dec));
      }
    }
    let typeText = '', mag = null, size = null;
    if (r.ref.kind === 'dso') {
      const o = resolveKey(cat, key);
      typeText = o.typeText;
      mag = o.mag;
      size = o.size;
      extra = conName(r.ref.o.con);
    } else if (r.ref.kind === 'star') {
      typeText = 'star';
      mag = cat.stars.mag[r.ref.i];
      extra = conName(cat.stars.con[r.ref.i]);
    } else if (r.ref.kind === 'con') typeText = 'constellation';
    else typeText = r.ref.kind === 'moon' ? 'the Moon' : r.ref.kind === 'sun' ? 'the Sun' : 'planet';
    if (alt != null && alt < horizon(az) && r.ref.kind !== 'con' && site) {
      const obj = resolveKey(cat, key, now, site);
      const rts = riseTransitSet(obj, site, now);
      extra = rts?.never ? 'never rises here' : rts?.rise ? `rises ${fmtTime(rts.rise)}` : 'below the horizon';
    }
    return { key, title: d.title, name: [d.name, d.extra].filter(Boolean).join(' · '), typeText, mag, size, alt, az, place: [alt != null && alt >= 0 ? skyPlace(az, alt) : '', extra].filter(Boolean).join(' · ') };
  });
  if (!rows.length) return html`<div class="empty">Nothing found for “${query}”. Try a Messier number (M13), an NGC number (NGC 7000), a name (Ring Nebula, Vega) or a planet.</div>`;
  return html`<div class="obj-list">${rows.map((it) => html`<${ObjRow} key=${it.key} it=${it} horizon=${horizon} />`)}</div>`;
}

function Lists({ cat, site }) {
  const { lists, log } = useStore((s) => ({ lists: s.user.lists, log: s.user.log }));
  const horizon = useHorizon();
  const [which, setWhich] = useState('list');
  const now = Date.now();
  const items = (keys) => keys.map((k) => {
    const o = resolveKey(cat, k, now, site);
    if (!o) return null;
    const p = site ? positionNow(o, site, now) : null;
    return { key: o.key, title: o.title, name: o.name || '', typeText: o.typeText, mag: o.mag, size: o.size, alt: p?.alt, az: p?.az, place: p ? skyPlace(p.az, p.alt) : '' };
  }).filter(Boolean);
  const myList = (Array.isArray(lists?.lists) ? lists.lists[0]?.items : null) || [];
  const entries = Array.isArray(log) ? log.slice().reverse() : [];
  return html`<div>
    <div class="find-head" style="position:static;padding-top:0">
      <${Chips} value=${which} onChange=${setWhich} options=${[['list', `My list (${myList.length})`], ['log', `Seen (${entries.length})`]]} />
    </div>
    ${which === 'list' && (myList.length
      ? html`<div class="obj-list">${items(myList).map((it) => html`<${ObjRow} key=${it.key} it=${it} horizon=${horizon} />`)}</div>`
      : html`<div class="empty">Your list is empty. Open any object and tap “Add to my list” to plan a night.</div>`)}
    ${which === 'log' && (entries.length
      ? html`<div class="obj-list">${entries.map((e) => html`<button class="obj" key=${e.t} onClick=${() => openOverlay('o', e.key)}>
          <span class="o-body"><span class="o-title"><b>${e.title || e.key}</b><span class="o-name">${fmtDate(e.t)} ${fmtTime(e.t)}</span></span>
          ${e.note && html`<span class="o-note">${e.note}</span>`}${e.eyepiece && html`<span class="o-meta">${e.eyepiece}</span>`}</span></button>`)}</div>`
      : html`<div class="empty">Nothing logged yet. When you have seen something, open it and tap “I saw it”.</div>`)}
  </div>`;
}

export function FindScreen() {
  const { cat, catStatus } = useStore((s) => ({ cat: s.cat, catStatus: s.catStatus }));
  const site = useSite();
  const [query, setQuery] = useState(() => sessionStorage.getItem('dob.q') || '');
  const [mode, setMode] = useState('tonight');
  const inputRef = useRef();
  useEffect(() => {
    if (catStatus === 'idle') loadCatalogs();
  }, [catStatus]);
  useEffect(() => sessionStorage.setItem('dob.q', query), [query]);
  const q = query.trim();
  return html`<div>
    <div class="find-head">
      <label class="search">
        <${Icon} name="find" />
        <input ref=${inputRef} type="search" value=${query} placeholder="M13, Ring Nebula, Vega, Jupiter…" enterkeyhint="search" autocomplete="off" autocapitalize="off" spellcheck=${false}
          onInput=${(e) => setQuery(e.target.value)} onKeyDown=${(e) => e.key === 'Enter' && e.target.blur()} aria-label="Search the sky" />
        ${query && html`<button class="icon-btn" aria-label="Clear" onClick=${() => { setQuery(''); inputRef.current && inputRef.current.focus(); }}><${Icon} name="close" size="20" /></button>`}
      </label>
      ${!q && html`<${Chips} value=${mode} onChange=${setMode} options=${[['tonight', 'Tonight'], ['lists', 'My list & logbook']]} />`}
    </div>
    ${!site && html`<div class="page"><div class="card"><h2>Where are you?</h2><p class="soft">Your location decides which part of the sky is above you.</p>
      <button class="btn primary" onClick=${() => go(['more', 'settings', 'site'])}>Set location</button></div></div>`}
    ${site && !cat && html`<div class="empty">${catStatus === 'error' ? 'Could not load the star and object lists from the telescope. Trying again…' : 'Loading the star and object lists…'}</div>`}
    ${site && cat && (q ? html`<${SearchResults} cat=${cat} site=${site} query=${q} />` : mode === 'tonight' ? html`<${Tonight} cat=${cat} site=${site} />` : html`<${Lists} cat=${cat} site=${site} />`)}
  </div>`;
}
