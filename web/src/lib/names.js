// Names: Greek letters, the 88 constellations (name and genitive), and common names of deep-sky
// objects that the catalogue does not carry (search aliases).

export const GREEK = {
  α: 'alpha', β: 'beta', γ: 'gamma', δ: 'delta', ε: 'epsilon', ζ: 'zeta', η: 'eta', θ: 'theta',
  ι: 'iota', κ: 'kappa', λ: 'lambda', μ: 'mu', ν: 'nu', ξ: 'xi', ο: 'omicron', π: 'pi', ρ: 'rho',
  σ: 'sigma', τ: 'tau', υ: 'upsilon', φ: 'phi', χ: 'chi', ψ: 'psi', ω: 'omega',
};
// Short forms people type (and the 3-letter forms used by many catalogues).
export const GREEK_ABBR = {
  alf: 'alpha', alp: 'alpha', bet: 'beta', gam: 'gamma', del: 'delta', eps: 'epsilon', zet: 'zeta',
  tet: 'theta', the: 'theta', iot: 'iota', kap: 'kappa', lam: 'lambda', omi: 'omicron', sig: 'sigma',
  ups: 'upsilon', ome: 'omega',
};
const SUPERSCRIPT = { '¹': '1', '²': '2', '³': '3', '⁴': '4', '⁵': '5', '⁶': '6', '⁷': '7', '⁸': '8', '⁹': '9', '⁰': '0' };

// [abbreviation, name, genitive]
export const CONSTELLATIONS = [
  ['And', 'Andromeda', 'Andromedae'], ['Ant', 'Antlia', 'Antliae'], ['Aps', 'Apus', 'Apodis'],
  ['Aqr', 'Aquarius', 'Aquarii'], ['Aql', 'Aquila', 'Aquilae'], ['Ara', 'Ara', 'Arae'],
  ['Ari', 'Aries', 'Arietis'], ['Aur', 'Auriga', 'Aurigae'], ['Boo', 'Boötes', 'Boötis'],
  ['Cae', 'Caelum', 'Caeli'], ['Cam', 'Camelopardalis', 'Camelopardalis'], ['Cnc', 'Cancer', 'Cancri'],
  ['CVn', 'Canes Venatici', 'Canum Venaticorum'], ['CMa', 'Canis Major', 'Canis Majoris'],
  ['CMi', 'Canis Minor', 'Canis Minoris'], ['Cap', 'Capricornus', 'Capricorni'], ['Car', 'Carina', 'Carinae'],
  ['Cas', 'Cassiopeia', 'Cassiopeiae'], ['Cen', 'Centaurus', 'Centauri'], ['Cep', 'Cepheus', 'Cephei'],
  ['Cet', 'Cetus', 'Ceti'], ['Cha', 'Chamaeleon', 'Chamaeleontis'], ['Cir', 'Circinus', 'Circini'],
  ['Col', 'Columba', 'Columbae'], ['Com', 'Coma Berenices', 'Comae Berenices'],
  ['CrA', 'Corona Australis', 'Coronae Australis'], ['CrB', 'Corona Borealis', 'Coronae Borealis'],
  ['Crv', 'Corvus', 'Corvi'], ['Crt', 'Crater', 'Crateris'], ['Cru', 'Crux', 'Crucis'],
  ['Cyg', 'Cygnus', 'Cygni'], ['Del', 'Delphinus', 'Delphini'], ['Dor', 'Dorado', 'Doradus'],
  ['Dra', 'Draco', 'Draconis'], ['Equ', 'Equuleus', 'Equulei'], ['Eri', 'Eridanus', 'Eridani'],
  ['For', 'Fornax', 'Fornacis'], ['Gem', 'Gemini', 'Geminorum'], ['Gru', 'Grus', 'Gruis'],
  ['Her', 'Hercules', 'Herculis'], ['Hor', 'Horologium', 'Horologii'], ['Hya', 'Hydra', 'Hydrae'],
  ['Hyi', 'Hydrus', 'Hydri'], ['Ind', 'Indus', 'Indi'], ['Lac', 'Lacerta', 'Lacertae'],
  ['Leo', 'Leo', 'Leonis'], ['LMi', 'Leo Minor', 'Leonis Minoris'], ['Lep', 'Lepus', 'Leporis'],
  ['Lib', 'Libra', 'Librae'], ['Lup', 'Lupus', 'Lupi'], ['Lyn', 'Lynx', 'Lyncis'], ['Lyr', 'Lyra', 'Lyrae'],
  ['Men', 'Mensa', 'Mensae'], ['Mic', 'Microscopium', 'Microscopii'], ['Mon', 'Monoceros', 'Monocerotis'],
  ['Mus', 'Musca', 'Muscae'], ['Nor', 'Norma', 'Normae'], ['Oct', 'Octans', 'Octantis'],
  ['Oph', 'Ophiuchus', 'Ophiuchi'], ['Ori', 'Orion', 'Orionis'], ['Pav', 'Pavo', 'Pavonis'],
  ['Peg', 'Pegasus', 'Pegasi'], ['Per', 'Perseus', 'Persei'], ['Phe', 'Phoenix', 'Phoenicis'],
  ['Pic', 'Pictor', 'Pictoris'], ['Psc', 'Pisces', 'Piscium'], ['PsA', 'Piscis Austrinus', 'Piscis Austrini'],
  ['Pup', 'Puppis', 'Puppis'], ['Pyx', 'Pyxis', 'Pyxidis'], ['Ret', 'Reticulum', 'Reticuli'],
  ['Sge', 'Sagitta', 'Sagittae'], ['Sgr', 'Sagittarius', 'Sagittarii'], ['Sco', 'Scorpius', 'Scorpii'],
  ['Scl', 'Sculptor', 'Sculptoris'], ['Sct', 'Scutum', 'Scuti'], ['Ser', 'Serpens', 'Serpentis'],
  ['Sex', 'Sextans', 'Sextantis'], ['Tau', 'Taurus', 'Tauri'], ['Tel', 'Telescopium', 'Telescopii'],
  ['Tri', 'Triangulum', 'Trianguli'], ['TrA', 'Triangulum Australe', 'Trianguli Australis'],
  ['Tuc', 'Tucana', 'Tucanae'], ['UMa', 'Ursa Major', 'Ursae Majoris'], ['UMi', 'Ursa Minor', 'Ursae Minoris'],
  ['Vel', 'Vela', 'Velorum'], ['Vir', 'Virgo', 'Virginis'], ['Vol', 'Volans', 'Volantis'],
  ['Vul', 'Vulpecula', 'Vulpeculae'],
];
export const CON = {};
for (const [abbr, name, gen] of CONSTELLATIONS) CON[abbr] = { abbr, name, gen };
export const conName = (abbr) => (CON[abbr] ? CON[abbr].name : abbr || '');

// Lower-case ASCII, no accents, Greek letters spelled out, superscripts to digits.
export function fold(s) {
  let out = '';
  for (const ch of String(s)) {
    if (GREEK[ch]) out += GREEK[ch] + ' ';
    else if (SUPERSCRIPT[ch]) out += SUPERSCRIPT[ch];
    else out += ch;
  }
  return out
    .normalize('NFD')
    .replace(/[̀-ͯ]/g, '')
    .toLowerCase()
    .replace(/[’'`]/g, '')
    .replace(/[^a-z0-9+\-. ]+/g, ' ')
    .replace(/\s+/g, ' ')
    .trim();
}

// Common names that are missing from the catalogue (or written differently there).
// key = catalogue id (as in dso.json, Messier objects via "M <n>"), value = extra names.
export const DSO_NAMES = {
  'M 1': ['Crab Nebula'], 'M 8': ['Lagoon Nebula'], 'M 11': ['Wild Duck Cluster'],
  'M 13': ['Great Hercules Cluster', 'Hercules Cluster'], 'M 16': ['Eagle Nebula', 'Pillars of Creation'],
  'M 17': ['Omega Nebula', 'Swan Nebula', 'Checkmark Nebula'], 'M 20': ['Trifid Nebula'],
  'M 22': ['Sagittarius Cluster'], 'M 24': ['Sagittarius Star Cloud'], 'M 27': ['Dumbbell Nebula'],
  'M 31': ['Andromeda Galaxy', 'Andromeda Nebula', 'Great Andromeda Galaxy'],
  'M 33': ['Triangulum Galaxy', 'Pinwheel of Triangulum'], 'M 34': ['Spiral Cluster'],
  'M 35': ['Shoe-Buckle Cluster'], 'M 37': ['Salt and Pepper Cluster'], 'M 40': ['Winnecke 4'],
  'M 42': ['Orion Nebula', 'Great Orion Nebula'], 'M 43': ["De Mairan's Nebula"],
  'M 44': ['Beehive Cluster', 'Praesepe'], 'M 45': ['Pleiades', 'Seven Sisters', 'Subaru'],
  'M 47': [], 'M 51': ['Whirlpool Galaxy'], 'M 57': ['Ring Nebula'], 'M 63': ['Sunflower Galaxy'],
  'M 64': ['Black Eye Galaxy'], 'M 65': ['Leo Triplet'], 'M 66': ['Leo Triplet'],
  'M 74': ['Phantom Galaxy'], 'M 76': ['Little Dumbbell Nebula'], 'M 77': ['Cetus A'],
  'M 78': ['Casper the Friendly Ghost'], 'M 81': ["Bode's Galaxy"], 'M 82': ['Cigar Galaxy'],
  'M 83': ['Southern Pinwheel Galaxy'], 'M 87': ['Virgo A', 'Smoking Gun'], 'M 97': ['Owl Nebula'],
  'M 101': ['Pinwheel Galaxy'], 'M 102': ['Spindle Galaxy'], 'M 104': ['Sombrero Galaxy'],
  'M 106': [], 'M 110': [],
  'NGC 869': ['Double Cluster'], 'NGC 884': ['Double Cluster'], 'NGC 253': ['Sculptor Galaxy', 'Silver Coin Galaxy'],
  'NGC 457': ['Owl Cluster', 'ET Cluster', 'Dragonfly Cluster'], 'NGC 281': ['Pacman Nebula'],
  'NGC 891': ['Silver Sliver Galaxy', 'Outer Limits Galaxy'], 'NGC 2237': ['Rosette Nebula'],
  'NGC 2239': ['Rosette Cluster'], 'NGC 2264': ['Cone Nebula', 'Christmas Tree Cluster'],
  'NGC 2392': ['Eskimo Nebula', 'Clown Face Nebula'], 'NGC 3242': ['Ghost of Jupiter'],
  'NGC 3628': ['Hamburger Galaxy', 'Leo Triplet'], 'NGC 4565': ['Needle Galaxy'],
  'NGC 4631': ['Whale Galaxy'], 'NGC 4656': ['Hockey Stick Galaxy'], 'NGC 6543': ["Cat's Eye Nebula"],
  'NGC 6826': ['Blinking Planetary'], 'NGC 6960': ['Western Veil Nebula', "Witch's Broom Nebula", 'Veil Nebula'],
  'NGC 6992': ['Eastern Veil Nebula', 'Network Nebula', 'Veil Nebula'], 'NGC 7000': ['North America Nebula'],
  'NGC 7009': ['Saturn Nebula'], 'NGC 7293': ['Helix Nebula'], 'NGC 7331': ['Deer Lick Group'],
  'NGC 7635': ['Bubble Nebula'], 'NGC 7662': ['Blue Snowball'], 'NGC 7789': ["Caroline's Rose Cluster"],
  'NGC 6888': ['Crescent Nebula'], 'NGC 2070': ['Tarantula Nebula'], 'NGC 5139': ['Omega Centauri'],
  'NGC 104': ['47 Tucanae'], 'NGC 4755': ['Jewel Box'], 'NGC 2683': ['UFO Galaxy'],
  'NGC 2903': [], 'NGC 4038': ['Antennae Galaxies'], 'NGC 6210': ['Turtle Nebula'],
  'NGC 40': ['Bow-Tie Nebula'], 'NGC 1499': ['California Nebula'], 'NGC 7023': ['Iris Nebula'],
  'NGC 2359': ["Thor's Helmet"], 'NGC 1501': ['Oyster Nebula'], 'NGC 6302': ['Bug Nebula', 'Butterfly Nebula'],
  'NGC 4594': ['Sombrero Galaxy'], 'NGC 7380': ['Wizard Nebula'], 'IC 1396': ["Elephant's Trunk Nebula"],
  'IC 1805': ['Heart Nebula'], 'IC 1848': ['Soul Nebula'], 'IC 434': ['Horsehead Nebula region'],
  'IC 2118': ['Witch Head Nebula'], 'IC 5146': ['Cocoon Nebula'], 'IC 4665': ['Summer Beehive Cluster'],
  'IC 2391': ['Omicron Velorum Cluster'], 'IC 2602': ['Southern Pleiades'],
  'NGC 6231': ['Northern Jewel Box'], 'NGC 2169': ['37 Cluster'], 'NGC 2301': ["Hagen's Cluster"],
  'NGC 7027': ['Magic Carpet Nebula'], 'NGC 6572': ['Emerald Nebula'], 'NGC 6818': ['Little Gem Nebula'],
  'NGC 1535': ["Cleopatra's Eye"], 'NGC 3132': ['Southern Ring Nebula'], 'NGC 4361': [],
  'HCG 92': ["Stephan's Quintet"], 'Cl 399': ['Coathanger', "Brocchi's Cluster"],
  'Mel 111': ['Coma Star Cluster'], 'C 41': ['Hyades'], 'NGC 2244': ['Rosette Cluster'],
  'NGC 5195': ['Whirlpool companion'], 'NGC 6633': ['Tweedledum Cluster'], 'IC 4756': ['Tweedledee Cluster', "Graff's Cluster"],
  'NGC 7243': [], 'NGC 6940': [], 'NGC 2158': [], 'NGC 6939': [], 'NGC 6946': ['Fireworks Galaxy'],
  'NGC 2419': ['Intergalactic Wanderer'], 'NGC 2403': [], 'NGC 4449': ['Box Galaxy'],
  'NGC 4490': ['Cocoon Galaxy'], 'NGC 4762': [], 'NGC 5907': ['Splinter Galaxy', 'Knife Edge Galaxy'],
  'NGC 3115': ['Spindle Galaxy'], 'NGC 7814': ['Little Sombrero'], 'NGC 6503': ['Lost-In-Space Galaxy'],
};

// Popular names of bright stars that are not IAU names in the catalogue, keyed by designation
// (search aliases), and the few that are better titles than the designation.
export const STAR_NAMES = {
  'ε¹ Lyr': ['Double Double', 'Epsilon Lyrae'], 'μ Cep': ['Garnet Star'], 'α CMa': ['Dog Star'],
  'α UMi': ['North Star', 'Pole Star'], 'θ¹ Ori': ['Trapezium'], 'ζ UMa': ['Mizar'],
  '61 Cyg': ["Piazzi's Flying Star"], 'β Per': ['Demon Star'],
};
export const STAR_TITLES = { 'ζ UMa': 'Mizar', 'μ Cep': 'Garnet Star', 'θ¹ Ori': 'Trapezium' };
