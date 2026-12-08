// Plain-words descriptions: object types, what an object looks like in a 16-inch, planets.
import { fmtSize } from './format.js';

export const TYPE_WORDS = {
  G: 'galaxy', GPair: 'pair of galaxies', GTrpl: 'trio of galaxies', GGroup: 'group of galaxies',
  GCl: 'globular cluster', OCl: 'open cluster', 'Cl+N': 'cluster with nebula', '*Ass': 'group of stars',
  PN: 'planetary nebula', HII: 'emission nebula', EmN: 'emission nebula', RfN: 'reflection nebula',
  Neb: 'nebula', SNR: 'supernova remnant', DrkN: 'dark nebula', Nova: 'old nova', '*': 'star',
  '**': 'double star', Other: 'other object', star: 'star', double: 'double star', planet: 'planet',
  moon: 'the Moon', sun: 'the Sun',
};

// One line for newcomers: what kind of thing this is.
export const TYPE_HELP = {
  G: 'Another galaxy like our Milky Way, millions of light years away.',
  GPair: 'Two galaxies close together in the sky, often interacting.',
  GTrpl: 'Three galaxies close together in the sky.',
  GGroup: 'A small group of galaxies.',
  GCl: 'A ball of hundreds of thousands of old stars orbiting our galaxy.',
  OCl: 'A group of young stars born together.',
  'Cl+N': 'Young stars still inside the gas cloud they formed from.',
  '*Ass': 'A loose group or a dense patch of Milky Way stars.',
  PN: 'Gas shells blown off by a dying Sun-like star. Nothing to do with planets.',
  HII: 'A cloud of gas glowing because hot young stars light it up.',
  EmN: 'A cloud of gas glowing because hot young stars light it up.',
  RfN: 'Dust reflecting the light of nearby stars.',
  Neb: 'A cloud of gas and dust.',
  SNR: 'Gas thrown out by a star that exploded.',
  DrkN: 'A dark dust cloud blocking the stars behind it.',
  '**': 'Two stars that look close together; often different colours.',
};

export const typeWords = (t) => TYPE_WORDS[t] || 'object';

// Hand-written notes for showpieces (keys: "M 13" for Messier objects, catalogue ids otherwise).
export const NOTES = {
  'M 1': 'The Crab Nebula: a pale, mottled oval left by a star that exploded in 1054.',
  'M 2': 'Rich globular: a bright core in a halo of stars that resolves well at high power.',
  'M 3': 'One of the finest globulars: thousands of stars, resolved almost to the core.',
  'M 4': 'Big, loose globular next to Antares, with a bar of stars across the middle.',
  'M 5': 'Superb globular: a blazing core with long chains of resolved stars.',
  'M 6': 'The Butterfly Cluster: bright stars in the shape of a butterfly. Low power.',
  'M 7': 'A huge, bright cluster: use your lowest power (or the finder).',
  'M 8': 'The Lagoon Nebula: a big glowing cloud split by a dark lane, with a star cluster. Great with a nebula filter.',
  'M 10': 'Bright globular that resolves well; its twin M12 is 3° away.',
  'M 11': 'The Wild Duck Cluster: a dense swarm of hundreds of stars, one of the best open clusters.',
  'M 12': 'Loose, bright globular that resolves easily.',
  'M 13': 'The great Hercules cluster: hundreds of stars resolved across a blazing core. A highlight.',
  'M 15': 'Bright globular with a very dense, almost star-like core.',
  'M 16': 'The Eagle Nebula: a cluster in faint nebula; a nebula filter shows the dark "pillars".',
  'M 17': 'The Swan (Omega) Nebula: bright and detailed, shaped like a swan or a check mark.',
  'M 20': 'The Trifid Nebula: a glowing cloud split into three by dark lanes, beside a fainter blue glow.',
  'M 22': 'Big, bright globular: hundreds of stars resolve easily.',
  'M 24': 'A huge patch of the Milky Way packed with stars: lowest power.',
  'M 27': 'The Dumbbell Nebula: a big, bright "apple core"; a nebula filter shows the fainter wings.',
  'M 31': 'The Andromeda Galaxy: a huge glowing oval with a bright core and dust lanes, plus two companion galaxies. Lowest power.',
  'M 32': 'Small, bright companion galaxy of Andromeda: an oval glow.',
  'M 33': 'The Triangulum Galaxy: large, faint, face-on spiral. Dark skies and low power show its arms.',
  'M 35': 'Rich, bright open cluster; the small faint cluster NGC 2158 sits next to it.',
  'M 36': 'Bright, compact open cluster, one of three in Auriga.',
  'M 37': 'The richest Auriga cluster: a sparkling swarm with an orange star in the middle.',
  'M 38': 'Open cluster with a cross-shaped pattern of stars.',
  'M 41': 'Bright open cluster below Sirius, with an orange star near the centre.',
  'M 42': 'The Orion Nebula: the best nebula in the sky. Glowing wings around the four Trapezium stars, detail at every power.',
  'M 44': 'The Beehive: a big cluster of bright stars. Use your lowest power.',
  'M 45': 'The Pleiades: bright blue stars, bigger than the eyepiece field. Lowest power or the finder.',
  'M 46': 'Rich open cluster with a small planetary nebula (NGC 2438) in front of it.',
  'M 47': 'Bright, scattered open cluster next to M46.',
  'M 51': 'The Whirlpool: two galaxies touching. Under dark skies a 16-inch shows the spiral arms.',
  'M 53': 'Compact globular that resolves at high power.',
  'M 57': 'The Ring Nebula: a small, bright smoke ring. Use high power.',
  'M 63': 'The Sunflower Galaxy: a bright oval with a mottled look.',
  'M 64': 'The Black Eye Galaxy: a bright oval with a dark dust patch beside the core.',
  'M 65': 'Bright galaxy of the Leo Triplet; M66 and NGC 3628 are in the same area.',
  'M 66': 'Brightest of the Leo Triplet, with a lumpy spiral structure.',
  'M 76': 'The Little Dumbbell: a small, two-lobed planetary nebula. Use high power.',
  'M 77': 'Small, bright galaxy with a star-like core.',
  'M 78': 'Bright reflection nebula: a fan of light around two stars.',
  'M 80': 'Small, very dense globular.',
  'M 81': "Bode's Galaxy: a bright spiral with a big glowing core. M82 fits in the same low-power view.",
  'M 82': 'The Cigar Galaxy: a bright streak crossed by dark lanes. Striking.',
  'M 92': 'A fine globular, often missed next to M13.',
  'M 94': 'Bright galaxy with an intense core.',
  'M 97': 'The Owl Nebula: a large round planetary; a nebula filter shows its two dark "eyes".',
  'M 101': 'The Pinwheel: large, faint, face-on spiral. Dark skies show its arms.',
  'M 104': 'The Sombrero: a bright edge-on galaxy with a sharp dark dust lane.',
  'M 106': 'Large, bright spiral galaxy.',
  'NGC 869': 'Half of the Double Cluster: two rich clusters side by side. Low power.',
  'NGC 884': 'Half of the Double Cluster: two rich clusters side by side. Low power.',
  'C 14': 'The Double Cluster: two rich star clusters side by side. Low power.',
  'NGC 7000': 'The North America Nebula: huge. Lowest power with a nebula filter, or the finder.',
  'NGC 6960': 'The western Veil: a thin filament of a supernova remnant. Spectacular with an OIII filter.',
  'NGC 6992': 'The eastern Veil: bright, braided filaments. Spectacular with an OIII filter.',
  'NGC 7662': 'The Blue Snowball: a small, bright bluish disk. High power.',
  'NGC 6543': "The Cat's Eye: a small, bright planetary with an inner shell at high power.",
  'NGC 2392': 'The Eskimo Nebula: a bright planetary with a central star and a halo "hood".',
  'NGC 3242': 'The Ghost of Jupiter: a bright blue-green planetary disk.',
  'NGC 7009': 'The Saturn Nebula: a bright planetary with faint extensions like rings.',
  'NGC 891': 'Thin edge-on galaxy with a dark dust lane. Faint but beautiful under dark skies.',
  'NGC 4565': 'The Needle: a long, thin edge-on galaxy with a dust lane and a bulge.',
  'NGC 4631': 'The Whale: a big, bright edge-on galaxy; the Hockey Stick (NGC 4656) is near.',
  'NGC 253': 'The Sculptor Galaxy: large, bright and mottled. Best when highest in the south.',
  'NGC 7331': "Bright spiral galaxy; Stephan's Quintet is half a degree away.",
  'NGC 457': 'The Owl (ET) Cluster: a cluster that looks like a figure with two bright eyes.',
  'NGC 7789': "Caroline's Rose: a rich cluster of faint stars in a rose pattern.",
  'NGC 6826': 'The Blinking Planetary: look straight at it and it fades; look aside and it returns.',
  'NGC 7293': 'The Helix Nebula: a very large, faint ring. Low power and an OIII filter.',
  'NGC 6888': 'The Crescent Nebula: a faint arc. Needs an OIII filter.',
  'NGC 2237': 'The Rosette Nebula: a large ring of nebula around a cluster. Nebula filter, low power.',
  'NGC 2239': 'The cluster in the middle of the Rosette Nebula.',
  'NGC 2264': 'The Christmas Tree Cluster, with the Cone Nebula at its tip (hard).',
  'NGC 4038': 'The Antennae: two colliding galaxies, a curved glow.',
  'HCG 92': "Stephan's Quintet: five small galaxies close together. Needs dark skies.",
  'NGC 2903': 'Bright spiral galaxy that Messier missed.',
  'NGC 5139': 'Omega Centauri: the biggest globular of all, low in the south from Europe.',
  'NGC 104': '47 Tucanae: a magnificent globular of the southern sky.',
  'NGC 7635': 'The Bubble Nebula: a faint arc around a star. Nebula filter.',
  'NGC 281': 'The Pacman Nebula: a cluster in faint nebula. Nebula filter.',
  'NGC 6946': 'The Fireworks Galaxy: large, faint face-on spiral.',
  'NGC 2419': 'The Intergalactic Wanderer: a distant globular, a small faint glow.',
  'NGC 4449': 'The Box Galaxy: a bright irregular galaxy with a rectangular look.',
  'B 33': 'The Horsehead: a dark horse head against a faint glow. Very hard: dark skies and an H-beta filter.',
  'NGC 2024': 'The Flame Nebula: glowing gas with dark lanes, next to Alnitak (move the star out of view).',
  'Cl 399': 'The Coathanger: ten stars shaped like a coat hanger. Lowest power or the finder.',
  'C 41': 'The Hyades: a big V of stars around Aldebaran. Too big for the telescope: binoculars.',
  'Mel 111': 'The Coma star cluster: too big for the telescope; binoculars.',
  'NGC 6210': 'The Turtle: a small, bright planetary. High power.',
  'NGC 40': 'The Bow-Tie: a small planetary with a bright central star.',
  'NGC 6572': 'Small, bright planetary with a vivid colour at high power.',
  'NGC 7027': 'Small, very bright planetary. High power.',
  'NGC 2158': 'Rich, faint cluster next to M35, like a distant globular.',
  'NGC 6231': 'Brilliant cluster in Scorpius, low from Europe.',
  'NGC 3628': 'The Hamburger: an edge-on galaxy with a dust lane, part of the Leo Triplet.',
  'NGC 5907': 'The Splinter: a long, thin edge-on galaxy.',
  'NGC 2683': 'The UFO Galaxy: a bright, tilted spiral.',
  'NGC 4244': 'The Silver Needle: a long, faint edge-on galaxy.',
  'NGC 4490': 'The Cocoon Galaxy: a bright, distorted galaxy with a small companion.',
  'IC 1396': "A huge faint nebula around a cluster; the Elephant's Trunk is in it. Finder-size.",
  'NGC 2359': "Thor's Helmet: a faint bubble around a hot star. OIII filter.",
  'NGC 1499': 'The California Nebula: huge and faint. Lowest power with an H-beta filter.',
  'NGC 7023': 'The Iris Nebula: a soft glow around a star.',
};

// How impressive a showpiece is in a 16-inch for a newcomer: 3 must-see, 2 great, 1 rewarding.
export const RATING = {
  'M 1': 2, 'M 2': 2, 'M 3': 3, 'M 4': 2, 'M 5': 3, 'M 6': 2, 'M 7': 2, 'M 8': 3, 'M 10': 2, 'M 11': 3,
  'M 12': 2, 'M 13': 3, 'M 15': 2, 'M 16': 2, 'M 17': 3, 'M 20': 2, 'M 22': 3, 'M 24': 2, 'M 27': 3,
  'M 31': 3, 'M 32': 1, 'M 33': 2, 'M 35': 2, 'M 36': 2, 'M 37': 3, 'M 38': 2, 'M 41': 2, 'M 42': 3,
  'M 44': 2, 'M 45': 3, 'M 46': 2, 'M 47': 2, 'M 51': 3, 'M 53': 2, 'M 57': 3, 'M 63': 2, 'M 64': 2,
  'M 65': 2, 'M 66': 2, 'M 76': 2, 'M 77': 1, 'M 78': 2, 'M 80': 1, 'M 81': 3, 'M 82': 3, 'M 92': 2,
  'M 94': 2, 'M 97': 2, 'M 101': 2, 'M 104': 3, 'M 106': 2,
  'NGC 869': 3, 'NGC 884': 3, 'C 14': 3, 'NGC 7000': 2, 'NGC 6960': 3, 'NGC 6992': 3, 'NGC 7662': 3,
  'NGC 6543': 3, 'NGC 2392': 3, 'NGC 3242': 2, 'NGC 7009': 2, 'NGC 891': 2, 'NGC 4565': 3, 'NGC 4631': 2,
  'NGC 253': 3, 'NGC 7331': 2, 'NGC 457': 3, 'NGC 7789': 2, 'NGC 6826': 2, 'NGC 7293': 2, 'NGC 6888': 1,
  'NGC 2237': 2, 'NGC 2239': 1, 'NGC 2264': 2, 'NGC 4038': 1, 'HCG 92': 1, 'NGC 2903': 2, 'NGC 5139': 3,
  'NGC 104': 3, 'NGC 7635': 1, 'NGC 281': 1, 'NGC 6946': 1, 'NGC 2419': 1, 'NGC 4449': 1, 'B 33': 1,
  'NGC 2024': 1, 'Cl 399': 2, 'C 41': 1, 'Mel 111': 1, 'NGC 6210': 2, 'NGC 40': 1, 'NGC 6572': 2,
  'NGC 7027': 2, 'NGC 2158': 1, 'NGC 6231': 2, 'NGC 3628': 2, 'NGC 5907': 1, 'NGC 2683': 1, 'NGC 4244': 1,
  'NGC 4490': 1, 'IC 1396': 1, 'NGC 2359': 1, 'NGC 1499': 1, 'NGC 7023': 1,
};
export const ratingOf = (o) => RATING[o.m ? `M ${o.m}` : o.id] || 0;

// Famous double stars (by designation in stars.json) with plain notes.
export const DOUBLES = [
  ['β¹ Cyg', 34, 'Albireo: a gold and a blue star, the most beautiful colour contrast in the sky.', 3],
  ['ε¹ Lyr', 2.3, 'The Double Double: at low power two stars; at high power each splits again.', 3],
  ['ζ UMa', 14.4, 'Mizar: an easy white pair; Alcor is nearby to the naked eye.', 2],
  ['γ¹ And', 9.6, 'Almach: a golden-orange star with a blue companion.', 3],
  ['γ¹ Leo', 4.6, 'Algieba: two golden stars, close together. High power.', 2],
  ['η Cas', 13, 'Achird: a yellow star with a red-orange companion.', 2],
  ['β Mon', 7, 'A beautiful triple star: three bluish stars in a curve.', 2],
  ['61 Cyg', 31, 'Two orange stars, one of the nearest star systems.'],
  ['ι Cnc', 31, 'A yellow star with a blue companion, like a winter Albireo.', 2],
  ['γ² Del', 9, 'A golden pair in the little Dolphin.', 2],
  ['α² CVn', 19, 'Cor Caroli: a white star with a fainter companion.'],
  ['ε Boo', 2.9, 'Izar: an orange star with a blue-green companion very close to it. High power, steady air.', 2],
  ['δ Cep', 41, 'A yellow star with a blue companion; easy.'],
  ['γ² Ari', 7.5, 'Mesarthim: two equal white stars, like a pair of eyes.'],
  ['ν¹ Dra', 62, 'Two equal white stars, wide apart. Low power.'],
  ['70 Oph', 6.5, 'An orange pair that orbit each other every 88 years.'],
  ['ζ¹ Aqr', 2.4, 'Two nearly equal stars, very close. High power.'],
  ['α Gem', 5, 'Castor: two bright white stars close together.'],
  ['α¹ Her', 4.6, 'Rasalgethi: an orange giant with a blue-green companion.'],
  ['ζ¹ Lyr', 44, 'An easy wide pair near Vega.'],
  ['η Per', 28, 'An orange star with a faint blue companion.'],
  ['α UMi', 18, 'Polaris: the North Star has a faint companion, easy in a 16-inch.'],
  ['γ Vir', 3, 'Porrima: two equal stars, slowly opening up.'],
  ['θ¹ Ser', 22, 'Alya: two equal white stars.'],
  ['24 Com', 20, 'An orange and a blue star, a spring Albireo.'],
  ['ψ¹ Dra', 30, 'An easy pair of white stars.'],
  ['ζ Ori', 2.4, 'Alnitak: a bright close pair at the end of Orion\'s belt.'],
  ['λ Ori', 4.4, 'Meissa: a bright star with a close companion.'],
  ['ι Ori', 11, 'A bright star with a faint companion, just south of the Orion Nebula.'],
  ['σ Ori', 13, 'A multiple star: a bright star with several fainter companions in a row.'],
  ['β Ori', 9.5, 'Rigel: a brilliant star with a small companion close to it.'],
  ['α Sco', 2.6, 'Antares: a red giant with a faint greenish companion. Needs steady air.'],
  ['ξ Boo', 5.4, 'A yellow and an orange star.'],
  ['β¹ Sco', 13.5, 'Acrab: a bright white pair.'],
  ['32 Eri', 6.9, 'An orange and a blue-green star.'],
  ['θ¹ Ori', 13, 'The Trapezium: four young stars in the heart of the Orion Nebula.', 3],
];

const NOTE_KEY = (o) => (o.m ? `M ${o.m}` : o.id);

function brightnessWord(o) {
  const m = o.mag;
  if (m == null) return '';
  if (m <= 7) return 'very bright';
  if (m <= 9.5) return 'bright';
  if (m <= 11.5) return 'fairly bright';
  if (m <= 13) return 'faint';
  return 'very faint';
}

// One line: what it looks like in a 16-inch Dobsonian.
export function describeDso(o) {
  const note = NOTES[NOTE_KEY(o)] || (o.c && NOTES[`C ${o.c}`]);
  if (note) return note;
  const b = brightnessWord(o);
  const size = o.maj || 0;
  const big = size >= 30;
  const flat = o.min && o.maj && o.min / o.maj < 0.3;
  const cap = (s) => s.charAt(0).toUpperCase() + s.slice(1);
  switch (o.type) {
    case 'G': {
      if (o.mag != null && o.mag > 13.5) return 'A very faint smudge: a challenge for dark skies.';
      const shape = flat ? 'thin edge-on galaxy' : o.min && o.maj && o.min / o.maj < 0.6 ? 'oval galaxy' : 'round galaxy';
      const lowSb = o.sb != null && o.sb > 23.5;
      return `${cap(b || 'faint')} ${size >= 8 ? 'large ' : ''}${shape}${lowSb ? ', spread out and dim' : ''}${o.mag != null && o.mag <= 10.5 && !lowSb ? ': a brighter core, some detail under dark skies' : ''}.`;
    }
    case 'GPair':
    case 'GTrpl':
    case 'GGroup':
      return `${cap(b || 'faint')} galaxies close together${o.mag != null && o.mag > 12.5 ? ': needs dark skies' : ''}.`;
    case 'GCl':
      if (o.mag != null && o.mag <= 7.5) return 'Bright globular: resolves into many stars at high power.';
      if (o.mag != null && o.mag <= 9.5) return 'Globular: a round glow that breaks into stars at its edges at high power.';
      return 'Faint globular: a small round glow.';
    case 'OCl':
      if (big) return 'Large, scattered cluster: use your lowest power.';
      if (o.mag != null && o.mag <= 7) return `Bright open cluster${size ? `, ${fmtSize(size)} across` : ''}.`;
      if (o.mag != null && o.mag <= 9.5) return 'Open cluster: a group of faint stars.';
      return 'Small, faint cluster.';
    case 'Cl+N':
      return 'Young stars in a glowing cloud; a nebula filter helps.';
    case '*Ass':
      return big ? 'A large star field: lowest power or binoculars.' : 'A loose group of stars.';
    case 'PN':
      if (o.mag != null && o.mag <= 9.5) return 'Bright planetary nebula: a small disk. Use high power and a nebula filter.';
      if (o.mag != null && o.mag <= 12) return 'Small planetary nebula: looks like a fuzzy star; zoom in and try a nebula filter.';
      return 'Faint planetary nebula: needs an OIII filter.';
    case 'HII':
    case 'EmN':
    case 'Neb':
      return big ? 'Large, faint glowing cloud: low power and a nebula filter.' : 'Glowing gas cloud: a nebula filter helps.';
    case 'RfN':
      return 'Faint glow of dust around stars: needs dark skies.';
    case 'SNR':
      return 'Faint remains of an exploded star: use an OIII filter.';
    case 'DrkN':
      return 'A dark cloud against the stars: dark skies and low power.';
    case '**':
      return 'Two stars close together.';
    case '*':
      return 'A star listed in the NGC/IC catalogue.';
    default:
      return 'An object of the NGC/IC catalogue.';
  }
}

export function describePlanet(body, info = {}) {
  const lit = info.illum != null ? Math.round(info.illum * 100) : null;
  const d = info.diam ? `${info.diam >= 100 ? Math.round(info.diam / 60) + '′' : Math.round(info.diam) + '″'}` : '';
  switch (body) {
    case 'Moon':
      return `The Moon${lit != null ? `, ${lit}% lit` : ''}: craters and mountains look best along the shadow line. Very bright: try your highest power.`;
    case 'Mercury':
      return `A tiny disk (${d}) low in the twilight; it shows phases like the Moon.`;
    case 'Venus':
      return `Dazzling; it shows phases like the Moon${lit != null ? ` (now ${lit}% lit)` : ''}. Best in twilight, before the sky is dark.`;
    case 'Mars':
      return info.diam > 12
        ? `An orange disk (${d}): look for a white polar cap and dark markings at high power.`
        : `A small orange disk (${d}); details need it to be closer to Earth.`;
    case 'Jupiter':
      return 'Cloud belts, the Great Red Spot (sometimes) and four bright moons that move night to night.';
    case 'Saturn':
      return "The rings, the gap in them (Cassini division) and the moon Titan. Unforgettable.";
    case 'Uranus':
      return `A small blue-green disk (${d}).`;
    case 'Neptune':
      return `A tiny blue disk (${d}); its moon Triton is a faint dot nearby.`;
    case 'Sun':
      return 'Never look at the Sun through the telescope or the finder: instant, permanent eye damage.';
    default:
      return '';
  }
}

export function describeStar(st) {
  const bv = st.bv;
  const colour = bv == null ? '' : bv > 1.4 ? 'orange-red' : bv > 0.8 ? 'orange' : bv > 0.4 ? 'yellow-white' : bv > 0 ? 'white' : 'blue-white';
  const dbl = DOUBLES.find((d) => d[0] === st.desig);
  if (dbl) return dbl[2];
  return `A ${colour ? colour + ' ' : ''}star. Stars stay points of light at any power: useful for alignment and focusing.`;
}
