// The telescope drawn live: the base turns and the tube tilts with the angle sensors. With a range it
// also shows where the tube can go: a band around the altitude bearing, stops at the measured ends, and
// hatching where it cannot go.
import { useEffect, useRef, useState } from 'preact/hooks';
import { html } from './html.js';
import { dobScene, DOB_AZ } from '../lib/dob.js';
import { wrap180 } from '../lib/vec.js';

const A0 = -20, A1 = 200; // drawn altitude span
const STOP = 5; // drawn width of a stop, degrees
const clampA = (a) => Math.max(A0, Math.min(A1, a));

// The measured ends from the safe limits (the limits sit `margin` of the measured range inside each end).
export function endsOf(safe, margin = 0.05) {
  const m = ((safe.max - safe.min) * margin) / (1 - 2 * margin);
  return { min: safe.min - m, max: safe.max + m };
}

// swept: {min, max} measured ends (degrees); safe: {min, max} the limits inside them, once set.
export function rangeArcs(swept, safe) {
  if (!swept || !(swept.max > swept.min)) return [];
  const lo = clampA(swept.min), hi = clampA(swept.max);
  const arcs = [
    { from: A0, to: lo - STOP, cls: 'nogo', hatch: true },
    { from: hi + STOP, to: A1, cls: 'nogo', hatch: true },
    { from: lo - STOP, to: lo, cls: 'stop', r: [0.82, 1.08] },
    { from: hi, to: hi + STOP, cls: 'stop', r: [0.82, 1.08] },
  ];
  if (safe && safe.max > safe.min) {
    arcs.push({ from: lo, to: safe.min, cls: 'margin' }, { from: safe.min, to: safe.max, cls: 'safe' }, { from: safe.max, to: hi, cls: 'margin' });
  } else arcs.push({ from: lo, to: hi, cls: 'swept' });
  return arcs;
}

// Readings arrive a few times a second: ease the drawing towards them so it moves smoothly.
function useEased(az, alt) {
  const cur = useRef(null);
  const target = useRef([az, alt]);
  const raf = useRef(0);
  const [, redraw] = useState(0);
  target.current = [az, alt];
  if (!cur.current || matchMedia('(prefers-reduced-motion: reduce)').matches) cur.current = [az, alt];
  useEffect(() => {
    let last = performance.now();
    const step = (now) => {
      const k = 1 - Math.exp(-(now - last) / 60);
      last = now;
      const c = cur.current, t = target.current;
      const d = [wrap180(t[0] - c[0]), t[1] - c[1]];
      if (Math.abs(d[0]) < 0.05 && Math.abs(d[1]) < 0.05) {
        cur.current = [t[0], t[1]];
        raf.current = 0;
      } else {
        cur.current = [c[0] + d[0] * k, c[1] + d[1] * k];
        raf.current = requestAnimationFrame(step);
      }
      redraw((n) => n + 1);
    };
    if (!raf.current) raf.current = requestAnimationFrame(step);
  }, [az, alt]);
  useEffect(() => () => cancelAnimationFrame(raf.current), []);
  return cur.current;
}

// az: degrees the base has turned from the drawing's home view (0 = tube plane towards the viewer);
// alt: tube altitude in degrees (0 level, 90 straight up, up to 180).
export function DobView({ az = 0, alt, swept, safe, guides, label = 'The telescope' }) {
  const have = isFinite(alt);
  const [a, b] = useEased(isFinite(az) ? az : 0, have ? clampA(alt) : 30);
  const arcs = rangeArcs(swept, safe);
  const s = dobScene({ az: DOB_AZ + a, alt: b, arcs, guides: guides ?? arcs.length > 0 });
  return html`<svg class=${'dob' + (have ? '' : ' off')} viewBox=${s.box} role="img" aria-label=${label}>
    ${s.faces.map((f) => html`<path class=${f.cls} d=${f.d} />${f.e ? html`<path class="te" d=${f.e} />` : null}`)}
    ${s.texts.map((t) => html`<text x=${t.x.toFixed(1)} y=${t.y.toFixed(1)} text-anchor=${t.anchor}>${t.text}</text>`)}
  </svg>`;
}
