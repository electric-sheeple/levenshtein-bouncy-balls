// Policies of the measured implementations, not the alternatives from older
// probes. Arrays hold [CPU, GPU]; the explorer supplies backend applicability.
export const switches = {
  P1: {
    a1: 'Run jobs or histograms', b: 'Run jobs or histograms',
    a2: ['Count inside the scan', 'Count across the warp'],
    c: 'Host byte histograms', mp: 'Host run-byte counts',
  },
  P2: {a1: 'Disjoint band ranges', c: '256-bit byte sets', mp: '256-bit byte sets'},
  P3: {
    a2: ['Longer word as pattern', 'Swap above 1,024 rows'],
    mp: ['Shorter if ≤64 bytes', 'Longer in fast kernels'],
  },

  J1: {
    a1: 'Text owns pattern bands', b: 'Tile owns several pairs',
    mp: ['Reusable text batches', 'Reusable warp waves'],
  },
  J2: {a1: 'Split by long-text count', mp: 'Flat and tall batches'},
  J3: {a1: 'Split tallest band', b: '∞ / 640 / 384 text bytes'},
  J4: {a2: 'Dynamic rank jobs', mp: 'Dynamic text batches'},
  J5: {a2: '≤96 strided jobs', c: 'Claim one batch', mp: '≤8 flat packs or 1 tall'},
  J6: {b: 'First tiles by worker ID'},
  J7: {a2: 'Block index = pair rank', c: 'Block or warp offset', mp: 'Warp and group index'},

  L1: {a1: 'First fit + 2 guard rows', b: 'First fit + 2 guard rows', mp: '8 / 16 / 32 / 64 bits'},
  L2: {a1: 'Pair eligible text scans', b: '2 texts for ≤2 packs'},
  L3: {a1: 'Pair two owners', b: 'Pair or split stripes'},
  L4: {a2: ['Up to 8 logical lanes', '32 lanes per pair'], mp: '1–4 blocks per lane'},
  L5: {a2: '1 or 2 matching scans'},
  L6: {
    c: 'Adaptive strip count',
    mp: ['One pair per lane', 'Power-of-two groups'],
  },
  L7: {c: 'Up to 4 pairs at ≤256 B', mp: 'Group if text ≤64 B'},

  U1: {
    a1: 'Myers difference bits', b: 'Myers difference bits', a2: 'Myers difference bits',
    c: ['Relative byte scores', 'Absolute 32-bit scores'], mp: 'Myers difference bits',
  },
  U2: {a2: ['64 rows per block', '32 rows per block'], mp: ['8 to 64 rows per block', '32 rows per block']},
  U3: {
    a1: 'Byte-indexed table', b: 'Byte-indexed table',
    a2: '16 + 16 masks per block',
    c: 'Compare bytes in tile', mp: 'Dense byte classes',
  },
  U4: {
    a1: 'Test pattern byte span', b: 'Test text byte span',
    mp: ['Mark one bit per byte', 'Class × block kernel'],
  },
  U5: {a2: 'Delay or lane lookups', mp: 'Lane k reads t − k'},
  U6: {a1: 'Prune at 6–20 blocks', b: 'Prune at 6–16 blocks', mp: 'Prune at 2–20 blocks'},
  U7: {c: ['8 × 4 cells', '1–8 × 2 or 6 × 1 cells']},
  U8: {
    a2: '2 carry bits per byte', c: ['Rebased bottom edges', 'Save row above 768 rows'],
    mp: '4-block panels above 20',
  },

  R1: {
    a1: 'Sum live column bits', b: 'Sum live column bits',
    a2: ['Sum block differences', 'Warp shuffle sum'],
    c: ['Sum bottom-edge changes', 'Lengths − corner score'],
    mp: ['Sum live column bits', 'Lane-group shuffle sum'],
  },
  R2: {
    a1: 'Up to 4 run rows per job', b: 'Up to 3 run rows per job',
    a2: 'Restore original indices', c: 'Preassigned pair slots',
    mp: ['Direct indexed writes', 'Host gathers GPU slots'],
  },
};

// Specialize the policy only when the target determines it. A switch may
// still branch on the shape or contents of individual pairs within one run.
export function setting(id, route, gpu, target) {
  const value = switches[id]?.[route];
  if (Array.isArray(value)) return value[gpu ? 1 : 0];
  if (!value || gpu || !target) return value ?? null;

  const narrow = target.device === 'gb10';
  const n = target.count;
  if (route === 'a2') {
    if (id === 'L5') return narrow ? 'One scan at a time' : 'Up to 2 matching scans';
    if (id === 'U5') return narrow ? 'Per-lane lookups' : 'Delayed mask vectors';
  }
  if (route === 'b') {
    if (id === 'J3') return n === 1 ? 'No text byte limit' : n <= 8 ? '640 text bytes' : '384 text bytes';
    if (id === 'J6' && narrow) return n === 20 ? 'X925 first, then A725' : 'X925 cores only';
    if (id === 'J6' && target.device === 'ryzen' && n === 8) return 'One L3 group';
    if (id === 'L3' && narrow) return '4 independent lanes';
  }
  if (route === 'a1' || route === 'b') {
    if (id === 'U4' && narrow) return 'Mark one bit per byte';
    if (id === 'R2' && (n === 1 || narrow)) return 'Count runs by text';
    if (route === 'a1' && narrow && (id === 'L2' || id === 'L3')) return 'One text at a time';
  }
  if (route === 'c' && id === 'L6') return narrow ? 'Up to 4 or 16 pairs' : 'Up to 4, 32 or 64 pairs';
  return value;
}

// Conceptual data flow, not a call graph. Each route/backend keeps only
// edges between its mapped decisions. A shortcut can bypass the entire scan.
export const edges = [
  ['P1','P2'], ['P1','P3'], ['P1','J1'], ['P1','R2'],
  ['P2','J1'], ['P2','J5'], ['P2','J7'], ['P2','R2'],
  ['P3','J4'], ['P3','J7'],

  ['J1','J2'], ['J1','J3'], ['J1','J6'], ['J1','J7'],
  ['J2','L1'], ['J3','L1'], ['J3','L3'], ['J4','J5'],
  ['J5','L4'], ['J5','L6'], ['J6','L3'], ['J7','L4'], ['J7','L6'], ['J7','L7'],

  ['L1','L2'], ['L1','U1'], ['L2','U3'], ['L3','U1'],
  ['L4','L5'], ['L4','U1'], ['L5','U5'], ['L6','U1'],
  ['L7','U1'],

  ['U1','U2'], ['U1','U3'], ['U1','U7'], ['U2','U8'],
  ['U2','U3'], ['U3','U4'], ['U3','U5'], ['U3','U7'],
  ['U4','U5'], ['U4','U6'], ['U7','U8'],
  ['U3','R1'], ['U5','R1'], ['U6','R1'], ['U8','R1'], ['R1','R2'],
];
