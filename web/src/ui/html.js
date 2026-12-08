import { h } from 'preact';
import htm from 'htm';

export const html = htm.bind(h);

// Icons: 24x24 strokes in currentColor.
const P = {
  find: 'M10.5 4a6.5 6.5 0 1 1 0 13 6.5 6.5 0 0 1 0-13zM15.5 15.5 20 20',
  chart: 'M12 3l2.1 5.6 5.9.3-4.6 3.7 1.6 5.7-5-3.3-5 3.3 1.6-5.7L4 8.9l5.9-.3z',
  scope: 'M4 14l12-7 2 3.5-12 7zM16 7l1.5-1 2 3.5-1.5 1M9 15.5 7 21M11 14.6l2 6.4',
  align: 'M12 2v5M12 17v5M2 12h5M17 12h5M12 8a4 4 0 1 1 0 8 4 4 0 0 1 0-8z',
  more: 'M5 12h.01M12 12h.01M19 12h.01',
  up: 'M12 19V5M5 12l7-7 7 7',
  down: 'M12 5v14M5 12l7 7 7-7',
  left: 'M19 12H5M12 5l-7 7 7 7',
  right: 'M5 12h14M12 5l7 7-7 7',
  close: 'M6 6l12 12M18 6 6 18',
  back: 'M15 5l-7 7 7 7',
  chev: 'M9 5l7 7-7 7',
  check: 'M5 12.5l4.5 4.5L19 7',
  plus: 'M12 5v14M5 12h14',
  trash: 'M5 7h14M10 7V4h4v3M7 7l1 13h8l1-13',
  sun: 'M12 8a4 4 0 1 1 0 8 4 4 0 0 1 0-8zM12 2v2M12 20v2M2 12h2M20 12h2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4',
  moon: 'M20 14.5A8 8 0 0 1 9.5 4a8 8 0 1 0 10.5 10.5z',
  theme: ['M12 3a9 9 0 1 1 0 18a9 9 0 0 1 0-18z', 'M12 3a9 9 0 0 1 0 18z'],
  full: 'M4 9V4h5M20 9V4h-5M4 15v5h5M20 15v5h-5',
  target: 'M12 3a9 9 0 1 1 0 18 9 9 0 0 1 0-18zM12 8a4 4 0 1 1 0 8 4 4 0 0 1 0-8zM12 11.5v1',
  fan: 'M12 12c0-4 1-8 4-8 2 0 3 2 1 5l-5 3zM12 12c4 0 8 1 8 4 0 2-2 3-5 1l-3-5zM12 12c0 4-1 8-4 8-2 0-3-2-1-5l5-3zM12 12c-4 0-8-1-8-4 0-2 2-3 5-1l3 5z',
  drop: 'M12 3c3 4.5 6 8 6 11a6 6 0 0 1-12 0c0-3 3-6.5 6-11z',
  calib: 'M3 12h3M18 12h3M12 3v3M12 18v3M7 7l2 2M15 15l2 2M17 7l-2 2M9 15l-2 2M12 9a3 3 0 1 1 0 6 3 3 0 0 1 0-6z',
  horizon: 'M2 18h20M3 18l4-6 3 3 4-7 3 5 4-2',
  book: 'M5 4h10a3 3 0 0 1 3 3v13H8a3 3 0 0 1-3-3zM5 17a3 3 0 0 1 3-3h10',
  gear: 'M12 9a3 3 0 1 1 0 6 3 3 0 0 1 0-6zM12 2l2 3 3.5-.5.5 3.5 3 2-2 3 .5 3.5-3.5.5-2 3-2-3-3.5.5-.5-3.5-3-2 2-3L4 5.5 7.5 5z',
  apps: 'M4 4h6v6H4zM14 4h6v6h-6zM4 14h6v6H4zM14 14h6v6h-6z',
  wand: 'M4 20 15 9M14 4v3M19 9h-3M17.5 5.5l-2 2M18 14v.01M10 4v.01',
  pulse: 'M3 12h4l2-6 4 12 2-6h6',
  save: 'M5 4h11l3 3v13H5zM8 4v5h7V4M8 20v-6h8v6',
  info: 'M12 3a9 9 0 1 1 0 18 9 9 0 0 1 0-18zM12 11v6M12 7.5v.5',
  list: 'M9 6h11M9 12h11M9 18h11M4 6h.01M4 12h.01M4 18h.01',
  eye: 'M2 12s3.5-7 10-7 10 7 10 7-3.5 7-10 7S2 12 2 12zM12 9a3 3 0 1 1 0 6 3 3 0 0 1 0-6z',
  park: 'M7 21V3h6a5 5 0 0 1 0 10H7',
  power: 'M12 3v8M6.3 6.3a8 8 0 1 0 11.4 0',
  bolt: 'M13 2 4 14h7l-1 8 9-12h-7z',
  stop: 'M6 6h12v12H6z',
  radar: 'M12 3a9 9 0 1 1 0 18 9 9 0 0 1 0-18zM12 7.5a4.5 4.5 0 1 1 0 9 4.5 4.5 0 0 1 0-9zM12 12l5-5',
  led: 'M4 4h4v4H4zM10 4h4v4h-4zM16 4h4v4h-4zM4 10h4v4H4zM16 10h4v4h-4zM4 16h4v4H4zM10 16h4v4h-4zM16 16h4v4h-4z',
  wifi: 'M2 9a15 15 0 0 1 20 0M5.5 12.5a10 10 0 0 1 13 0M9 16a5 5 0 0 1 6 0M12 19.5v.01',
  battery: 'M3 8h15v8H3zM21 11v2',
  thermo: 'M10 13V5a2 2 0 1 1 4 0v8a4 4 0 1 1-4 0z',
  star: 'M12 3l2.1 5.6 5.9.3-4.6 3.7 1.6 5.7-5-3.3-5 3.3 1.6-5.7L4 8.9l5.9-.3z',
  play: 'M7 5l12 7-12 7z',
  pause: 'M7 5h3v14H7zM14 5h3v14h-3z',
  edit: 'M4 20h4L19 9l-4-4L4 16zM14 6l4 4',
  download: 'M12 4v11M7 10l5 5 5-5M5 20h14',
  upload: 'M12 20V9M7 14l5-5 5 5M5 4h14',
};

export function Icon({ name, size, cls }) {
  const d = P[name] || P.info;
  // [outline, filled part] for the few icons that need a solid area.
  return html`<svg viewBox="0 0 24 24" width=${size || 24} height=${size || 24} class=${cls || ''} fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${Array.isArray(d) ? html`<path d=${d[0]} /><path d=${d[1]} fill="currentColor" stroke="none" />` : html`<path d=${d} />`}</svg>`;
}
