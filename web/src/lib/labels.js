// Label placement for the sky chart. Labels are placed by priority (highest first); one that would
// overlap a label already placed tries its alternative positions, otherwise it is left out.
// Obstacles reserve space without being drawn: hard ones (compass letters, planet discs) are never
// covered; soft ones (deep-sky symbols) are avoided when another position is free, and always by
// `strict` labels (constellation names).
//   cand: {text, x, y, prio, font?, align?: 'left'|'center'|'right', h?: px, alts?: [[dx, dy, align?], ...],
//          strict?: true} or {obstacle: true, soft?: true, box: [x0, y0, x1, y1]}
//   measure(text, font) -> width in px
export function placeLabels(cands, measure, { pad = 2 } = {}) {
  const hard = [], soft = [], placed = [];
  for (const c of cands) if (c.obstacle) (c.soft ? soft : hard).push(c.box);
  const hits = (list, b) => list.some((o) => b[0] < o[2] && b[2] > o[0] && b[1] < o[3] && b[3] > o[1]);
  const order = cands
    .map((c, i) => [c, i])
    .filter(([c]) => !c.obstacle)
    .sort((a, b) => b[0].prio - a[0].prio || a[1] - b[1]);
  const out = [];
  for (const [c] of order) {
    const tw = measure(c.text, c.font);
    const hh = c.h || 14;
    let best = null, fallback = null;
    for (const [dx, dy, al] of c.alts || [[0, 0]]) {
      const align = al || c.align || 'left';
      const x = c.x + dx, y = c.y + dy;
      const x0 = align === 'center' ? x - tw / 2 : align === 'right' ? x - tw : x;
      const box = [x0 - pad, y - hh / 2, x0 + tw + pad, y + hh / 2];
      if (hits(placed, box) || hits(hard, box)) continue;
      const spot = { x, y, align, box };
      if (!hits(soft, box)) {
        best = spot;
        break;
      }
      if (!fallback && !c.strict) fallback = spot;
    }
    const s = best || fallback;
    if (!s) continue;
    placed.push(s.box);
    out.push({ ...c, ...s });
  }
  return out;
}
