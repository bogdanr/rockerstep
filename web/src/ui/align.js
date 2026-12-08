// Align: start-of-night choices and flows (same spot, two unnamed stars, third star, known star).
import { useMemo, useState } from 'preact/hooks';
import { html, Icon } from './html.js';
import { store, useStore, useTick, toast } from './store.js';
import { call } from './conn.js';
import { Action, PageTitle, Chips, askConfirm, SkyDot } from './kit.js';
import { go, back } from './router.js';
import { useSite, refreshAlign, eyepieceOf, loadCatalogs } from './data.js';
import { Pad } from './control.js';
import { identify, alignCoords, brightStarsUp } from '../lib/starid.js';
import { makeFrame, frameAltAz } from '../lib/coords.js';
import { sepAzAlt, wrap180 } from '../lib/vec.js';
import { fmtArcmin, fmtTime, skyPlace, fmtDeg, fmtMag } from '../lib/format.js';

export function accuracyText(rms, fieldRadius, epName) {
  if (rms == null) return '';
  const r = fieldRadius * 60; // arcmin
  const a = `Pointing accuracy about ${fmtArcmin(Math.max(rms, 0.3))}`;
  if (rms < 0.25 * r) return `${a}: an object will land near the middle of your ${epName} eyepiece.`;
  if (rms < 0.6 * r) return `${a}: an object will land well inside the field of your ${epName} eyepiece.`;
  if (rms < r) return `${a}: an object will land in the field of your ${epName} eyepiece, maybe near the edge.`;
  return `${a}: objects will land close to the field; centre them with the arrows, then sync to improve.`;
}

function useAlignState() {
  return useStore((s) => ({
    a: s.align, st: s.st?.align, aligned: !!s.st?.align?.aligned, conn: s.conn.status,
    free: !!s.st?.mount?.axes?.every((x) => x.free), az: s.st?.mount?.az, alt: s.st?.mount?.alt, ep: eyepieceOf(s),
  }));
}

function Summary() {
  const { a, st, ep } = useAlignState();
  const aligned = st?.aligned;
  const pts = a?.list || [];
  let title, text;
  if (!aligned) {
    title = 'Not aligned yet';
    text = 'The telescope knows its own angles, but not yet where the sky is. Aligning takes about two minutes, once per night.';
  } else if (pts.length === 0) {
    title = 'Aligned from last time';
    text = 'Using the saved orientation (same spot). Check it: go to a bright star; if it is not centred, centre it and add it with “I know which star this is”.';
  } else if (pts.length === 1) {
    title = `Aligned on ${pts[0].name}`;
    text = 'One star is enough near that star. Add a second star for the whole sky.';
  } else {
    title = `Aligned on ${pts.length} stars`;
    text = accuracyText(a.rms, ep.radius, ep.name);
  }
  return html`<div class="card">
    <h2>${title}</h2>
    <p class="soft">${text}</p>
    ${a && aligned && a.tilt != null && pts.length >= 2 && html`<p class="small muted">The base is tilted ${fmtDeg(a.tilt)} from level${a.tilt > 4 ? ': that is a lot; check the identification or level the base' : ''}${a.calibrated ? ' · sky calibration in use' : ''}.</p>`}
  </div>`;
}

function PointList() {
  const a = useStore((s) => s.align);
  const pts = a?.list || [];
  if (!pts.length) return null;
  return html`<div>
    <h3 class="section-title">Alignment stars</h3>
    <table class="pts"><thead><tr><th>Star</th><th>Time</th><th class="r">Off by</th><th></th></tr></thead><tbody>
      ${pts.map((p) => html`<tr key=${p.id}>
        <td>${p.name || 'star'}${p.enabled === false ? ' (off)' : ''}</td><td>${fmtTime(p.t)}</td>
        <td class="r">${pts.length >= 2 ? fmtArcmin(Math.hypot(p.resAz, p.resAlt) / 60) : '—'}</td>
        <td class="r"><button class="icon-btn" aria-label=${`Remove ${p.name}`} onClick=${async () => {
          if (!(await askConfirm({ title: `Remove ${p.name}?`, text: 'The alignment is recomputed from the other stars.', ok: 'Remove' }))) return;
          try {
            await call('align.remove', { id: p.id });
            await refreshAlign();
          } catch (e) {
            toast(e.message, { error: true });
          }
        }}><${Icon} name="trash" size="20" /></button></td></tr>`)}
    </tbody></table>
    <p class="small muted" style="margin-top:6px">“Off by” is how far each star is from where the fitted alignment puts it. A star far off the others was probably centred badly or misidentified: remove it.</p>
  </div>`;
}

function Overview() {
  const { a, st, conn } = useAlignState();
  const n = a?.list?.length || 0;
  const disabled = conn !== 'open';
  const same = async () => {
    try {
      await call('align.sameSpot');
      await refreshAlign();
      toast('Using the alignment from last time');
    } catch (e) {
      toast(e.message, { error: true });
    }
  };
  return html`<div class="page">
    <${PageTitle} title="Align" />
    <${Summary} />
    ${a?.sameSpotAvailable && n === 0 && html`<button class="choice" disabled=${disabled} onClick=${same}>
      <span class="glyph"><${Icon} name="park" /></span>
      <span><b>Same spot as last time</b><span>The telescope stands exactly where it stood last time (marks on the floor, same patio slab). No stars needed.</span></span>
    </button>`}
    <button class=${'choice' + (n < 2 ? ' recommended' : '')} disabled=${disabled} onClick=${() => go(['align', 'two'])}>
      <span class="glyph"><${Icon} name="star" /></span>
      <span><b>Align on two bright stars${n < 2 ? html`<span class="tag">start here</span>` : ''}</b><span>No names needed: centre any bright star, then another one far from it. The app works out which stars they are.</span></span>
    </button>
    ${n >= 1 && html`<button class=${'choice' + (n === 2 ? ' recommended' : '')} disabled=${disabled} onClick=${() => go(['align', 'third'])}>
      <span class="glyph"><${Icon} name="plus" /></span>
      <span><b>Add a third star for better accuracy${n === 2 ? html`<span class="tag">recommended</span>` : ''}</b><span>The telescope goes near a suggested star, you centre it. A third star also corrects the altitude zero.</span></span>
    </button>`}
    <button class="choice" disabled=${disabled} onClick=${() => go(['align', 'known'])}>
      <span class="glyph"><${Icon} name="eye" /></span>
      <span><b>I know which star this is</b><span>Pick the star you have centred from a short list of bright stars.</span></span>
    </button>
    <${PointList} />
    ${(n > 0 || st?.aligned) && html`<${Action} cls="quiet" icon="trash" confirm=${{ title: 'Start over?', text: 'This forgets tonight’s alignment stars. The saved “same spot” alignment and the sky calibration stay.', ok: 'Start over' }}
      onClick=${async () => { await call('align.clear'); await refreshAlign(); }}>Start over</${Action}>`}
    <p class="small muted">Tip: alignment stars far apart (60-120°) and not too low give the best result. Precise centring matters: use a high-power eyepiece if you have one.</p>
  </div>`;
}

// ---------- two unnamed stars
function placeOf(c, k, site) {
  return c.alts ? skyPlace(c.azs[k], c.alts[k]) : '';
}

function TwoStars() {
  const { conn, free, az, alt } = useAlignState();
  const cat = useStore((s) => s.cat);
  const site = useSite();
  const [caps, setCaps] = useState([]);
  const [res, setRes] = useState(null);
  const [showAlt, setShowAlt] = useState(false);
  const [done, setDone] = useState(null);
  if (!cat) loadCatalogs();
  const want = res && !res.confident && caps.length < 3 ? 3 : 2;
  const capture = async () => {
    const c = await call('align.capture');
    const next = [...caps, c];
    setCaps(next);
    if (next.length >= 2 && cat && site) {
      const r = identify(cat, next.slice(0, Math.min(next.length, 3)), site);
      setRes(r);
      setShowAlt(false);
    }
  };
  const apply = async (stars) => {
    let last = null;
    for (let k = 0; k < stars.length; k++) {
      const c = alignCoords(stars[k], k);
      last = await call('align.add', { capture: caps[k].id, ...c });
    }
    await refreshAlign();
    setDone({ names: stars.map((s) => s.name), status: last });
  };
  const sep = caps.length >= 2 ? sepAzAlt(caps[0].mAz, caps[0].mAlt, caps[1].mAz, caps[1].mAlt) : null;
  const step = caps.length;
  if (done) {
    const ep = eyepieceOf(store);
    return html`<div class="page">
      <${PageTitle} title="Aligned" onBack=${() => back(['align'])} />
      <div class="card"><h2>${done.names.join(' and ')}</h2>
        <p class="soft">${accuracyText(store.align?.rms, ep.radius, ep.name)}</p></div>
      <button class="choice recommended" onClick=${() => go(['align', 'third'])}><span class="glyph"><${Icon} name="plus" /></span>
        <span><b>Add a third star</b><span>Strongly suggested: it checks the first two and also corrects the altitude zero.</span></span></button>
      <button class="btn wide" onClick=${() => go(['find'])}>Find something to look at</button>
    </div>`;
  }
  return html`<div class="page">
    <${PageTitle} title="Two bright stars" onBack=${() => back(['align'])} />
    ${step < want && html`<div class="card">
      <p class="muted small">Star ${step + 1} of ${want}</p>
      <h2>${step === 0 ? 'Point at any bright star' : step === 1 ? 'Now a second bright star, far from the first' : 'One more bright star, away from the other two'}</h2>
      <p class="soft">${step === 0
        ? 'Choose one of the brightest stars you can see (a bright planet works too). Centre it in the eyepiece, then tap the button.'
        : 'Best 60-120° away from the first one. Centre it in the eyepiece, then tap the button.'}</p>
      ${!free ? html`<${Pad} small=${true} />` : html`<p class="small muted">Drives are free: push the tube by hand.</p>`}
      <${Action} cls="primary big wide" disabled=${conn !== 'open'} onClick=${capture}>It’s in the middle</${Action}>
      ${caps.length > 0 && html`<p class="small muted">${caps.map((c, k) => `Star ${k + 1}: ${fmtDeg(c.mAlt, 0)} up, captured ${fmtTime(c.t)}`).join(' · ')}</p>`}
    </div>`}
    ${sep != null && sep < 15 && !done && html`<div class="warn-box"><b>These two stars are only ${Math.round(sep)}° apart.</b>
      <p class="soft small">The alignment will be weak away from them. Better: pick a second star further away.</p>
      <button class="btn small" onClick=${() => { setCaps(caps.slice(0, 1)); setRes(null); }}>Use another second star</button></div>`}
    ${res && (!cat || !site) && html`<p class="soft">Waiting for the catalogue and your location…</p>`}
    ${res && res.ranked.length === 0 && html`<div class="card"><h2>No match</h2>
      <p class="soft">These two pointings do not match any pair of bright stars. Check that the location and time are right and that the altitude zero is set (Settings → Setup), then try again with the brightest stars.</p>
      <button class="btn" onClick=${() => { setCaps([]); setRes(null); }}>Try again</button></div>`}
    ${res && res.ranked.length > 0 && (res.confident ? html`<div class="card">
        <p class="muted small">Found</p>
        <h2>${res.ranked[0].stars.map((s) => s.name).join(' and ')}</h2>
        <p class="soft small">${res.ranked[0].stars.map((s, k) => `${s.name}: ${placeOf(s, k, site)}`).join(' · ')}</p>
        <${Action} cls="primary big wide" onClick=${() => apply(res.ranked[0].stars)}>Yes, align</${Action}>
        <button class="btn quiet wide" onClick=${() => setShowAlt(!showAlt)}>Not right? Show other matches</button>
      </div>` : html`<div class="card">
        <h2>${caps.length >= 3 ? 'Which stars were they?' : 'Two possible pairs'}</h2>
        <p class="soft">${caps.length >= 3 ? 'Pick the right one.' : 'Pick the right pair, or add a third star and the app will decide.'}</p>
      </div>`)}
    ${res && res.ranked.length > 0 && (!res.confident || showAlt) && html`<div>
      ${res.ranked.slice(0, 3).map((r) => html`<button class="choice" style="margin-top:8px" onClick=${() => apply(r.stars)}>
        <span><b>${r.stars.map((s) => s.name).join(', ')}</b><span>${r.stars.map((s, k) => placeOf(s, k, site)).join(' · ')}</span></span></button>`)}
      ${!res.confident && caps.length < 3 && html`<p class="small muted" style="margin-top:10px">Or centre a third bright star above to decide automatically.</p>`}
    </div>`}
  </div>`;
}

// ---------- third star (GoTo a suggested star, centre, sync)
function Third() {
  const { conn, free, az, alt } = useAlignState();
  const cat = useStore((s) => s.cat);
  const a = useStore((s) => s.align);
  const site = useSite();
  const tick = useTick(30000);
  const [chosen, setChosen] = useState(null);
  if (!cat) loadCatalogs();
  const list = useMemo(() => {
    if (!cat || !site) return [];
    const used = (a?.list || []).map((p) => frameAltAz(makeFrame(tick, site.lat, site.lon), p.ra, p.dec));
    return brightStarsUp(cat, tick, site, { magLimit: 2.3, minAlt: 25 })
      .filter((s) => s.alt < 75)
      .map((s) => ({ ...s, far: used.length ? Math.min(...used.map((u) => sepAzAlt(u.az, u.alt, s.az, s.alt))) : 90 }))
      .filter((s) => s.far > 30)
      .sort((x, y) => (y.far - 2 * y.mag) - (x.far - 2 * x.mag))
      .slice(0, 5);
  }, [cat, site, tick, a]);
  return html`<div class="page">
    <${PageTitle} title="Add a star" onBack=${() => back(['align'])} />
    ${!chosen && html`<p class="lead">Pick a star: the telescope goes near it${free ? ' (drives are free: you will push using the radar)' : ''}. Then you centre it and tap “Centred”.</p>`}
    ${!chosen && list.map((s) => html`<button class="choice" key=${s.name} onClick=${async () => {
      try {
        if (free) await call('mount.target', { ra: s.ra, dec: s.dec, pmra: s.pmra || 0, pmdec: s.pmdec || 0, name: s.name, radar: true });
        else await call('mount.goto', { ra: s.ra, dec: s.dec, pmra: s.pmra || 0, pmdec: s.pmdec || 0, name: s.name });
        setChosen(s);
      } catch (e) {
        toast(e.message, { error: true });
      }
    }}><${SkyDot} az=${s.az} alt=${s.alt} size=${44} />
      <span><b>${s.name}</b><span>${skyPlace(s.az, s.alt)} · ${fmtMag(s.mag)} · ${Math.round(s.far)}° from your other stars</span></span></button>`)}
    ${!chosen && cat && list.length === 0 && html`<div class="empty">No suitable bright star right now. Use “I know which star this is” instead.</div>`}
    ${chosen && html`<${CentreAndAdd} star=${chosen} free=${free} conn=${conn} onDone=${() => setChosen(null)} />`}
  </div>`;
}

function CentreAndAdd({ star, free, conn, onDone }) {
  const t = useStore((s) => ({ slewing: !!s.st?.mount?.slewing, dist: s.st?.mount?.target?.dist }));
  const [added, setAdded] = useState(null);
  if (added) return html`<div class="card"><h2>${star.name} added</h2><p class="soft">${accuracyText(added.rms, eyepieceOf(store).radius, eyepieceOf(store).name)}</p>
    <div class="row-btns"><button class="btn" onClick=${onDone}>Add another</button><button class="btn primary" onClick=${() => go(['find'])}>Done</button></div></div>`;
  return html`<div class="card">
    <h2>Centre ${star.name}</h2>
    <p class="soft">${t.slewing ? 'The telescope is moving…' : `It should be in or near the eyepiece field. Centre it ${free ? 'by hand' : 'with the arrows'}, then tap Centred.`}</p>
    ${!free && html`<${Pad} small=${true} />`}
    <${Action} cls="primary big wide" disabled=${conn !== 'open' || t.slewing} onClick=${async () => {
      const r = await call('align.add', { ra: star.ra, dec: star.dec, pmra: star.pmra || 0, pmdec: star.pmdec || 0, name: star.name });
      await refreshAlign();
      setAdded(r);
    }}>Centred</${Action}>
    <button class="btn quiet wide" onClick=${onDone}>Pick another star</button>
  </div>`;
}

// ---------- I know which star this is
function Known() {
  const { conn, free, az, alt, aligned } = useAlignState();
  const cat = useStore((s) => s.cat);
  const site = useSite();
  const tick = useTick(30000);
  const [dir, setDir] = useState(aligned ? 'near' : 'all');
  const [chosen, setChosen] = useState(null);
  const [added, setAdded] = useState(null);
  if (!cat) loadCatalogs();
  const list = useMemo(() => {
    if (!cat || !site) return [];
    let l = brightStarsUp(cat, tick, site, { magLimit: 3.0, minAlt: 5 });
    const centre = { N: 0, E: 90, S: 180, W: 270 }[dir];
    if (centre != null) l = l.filter((s) => Math.abs(wrap180(s.az - centre)) <= 50);
    if (dir === 'near' && az != null) l = l.filter((s) => sepAzAlt(s.az, s.alt, az, alt) < 25);
    return l.sort((x, y) => Math.abs(x.alt - (alt ?? 45)) - Math.abs(y.alt - (alt ?? 45))).slice(0, 30);
  }, [cat, site, tick, dir, Math.round(az ?? 0), Math.round(alt ?? 0)]);
  if (added) return html`<div class="page"><${PageTitle} title="Added" onBack=${() => back(['align'])} />
    <div class="card"><h2>${added.name}</h2><p class="soft">${added.text}</p>
    <div class="row-btns"><button class="btn" onClick=${() => { setAdded(null); setChosen(null); }}>Add another</button><button class="btn primary" onClick=${() => go(['find'])}>Done</button></div></div></div>`;
  return html`<div class="page">
    <${PageTitle} title="I know this star" onBack=${() => back(['align'])} />
    ${!chosen && html`<p class="lead">Centre the star in the eyepiece, then pick it. Stars nearest to the telescope’s current height are first.</p>`}
    ${!chosen && html`<${Chips} value=${dir} onChange=${setDir} options=${[...(aligned ? [['near', 'Near the telescope']] : []), ['all', 'Everywhere'], ['N', 'North'], ['E', 'East'], ['S', 'South'], ['W', 'West']]} />`}
    ${!chosen && html`<div>${list.map((s) => html`<button class="obj" key=${s.name} onClick=${() => setChosen(s)}>
      <${SkyDot} az=${s.az} alt=${s.alt} scope=${aligned ? { az, alt } : null} />
      <span class="o-body"><span class="o-title"><b>${s.name}</b><span class="o-name">${s.desig && s.desig !== s.name ? s.desig : s.kind === 'planet' ? 'planet' : ''}</span><span class="o-alt">${Math.round(s.alt)}°</span></span>
      <span class="o-meta">${skyPlace(s.az, s.alt)} · ${fmtMag(s.mag)}</span></span></button>`)}
      ${cat && list.length === 0 && html`<div class="empty">No bright star in that direction. Try “Everywhere”.</div>`}</div>`}
    ${chosen && html`<div class="card">
      <h2>${chosen.name}</h2>
      <p class="soft">Make sure ${chosen.name} is in the middle of the eyepiece${free ? '' : ' (use the arrows)'}, then tap the button.</p>
      ${!free && html`<${Pad} small=${true} />`}
      <${Action} cls="primary big wide" disabled=${conn !== 'open'} onClick=${async () => {
        const r = await call('align.add', { ra: chosen.ra, dec: chosen.dec, pmra: chosen.pmra || 0, pmdec: chosen.pmdec || 0, name: chosen.name });
        await refreshAlign();
        const ep = eyepieceOf(store);
        setAdded({ name: chosen.name, text: r.points >= 2 ? accuracyText(r.rms, ep.radius, ep.name) : 'One star: the telescope is aligned near it. Add a second star far away for the whole sky.' });
      }}>Align on ${chosen.name}</${Action}>
      <button class="btn quiet wide" onClick=${() => setChosen(null)}>Back to the list</button>
    </div>`}
  </div>`;
}

export function AlignScreen({ sub }) {
  if (sub === 'two') return html`<${TwoStars} />`;
  if (sub === 'third') return html`<${Third} />`;
  if (sub === 'known') return html`<${Known} />`;
  return html`<${Overview} />`;
}

