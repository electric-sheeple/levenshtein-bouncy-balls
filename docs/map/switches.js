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

// A data link names a value used by the receiver, not necessarily a memory
// copy. A choice constrains another decision; a skip writes a solved pair.
// Levels group related concepts, so a planner can also link up a level.
const data = (from,to,label,detail) => ({from,to,label,detail,kind:'data'});
const choice = (from,to,label,detail) => ({from,to,label,detail,kind:'choice'});
const skip = (from,label,detail) => ({from,to:'R2',label,detail,kind:'skip'});

const run = skip('P1','Run distance','A count of the repeated byte gives the distance without a matrix scan.');
const disjoint = skip('P2','Longer length','If the two byte sets are disjoint, the longer length is the distance.');
const distance = data('R1','R2','Pair distance','The original word indices determine the output slot, regardless of completion order.');
const differences = data('U1','R1','Final difference bits','Count the rises and falls in the live rows of the final column.');
const matches = data('U3','U1','Match bits','The bit for each pattern row says whether it matches the current text byte.');
const bounds = data('U6','U1','Active block range','In a bounded scan, the next section updates only blocks inside the current bounds.');

// A1 and B both pack short patterns. Ownership and the treatment of a
// half-full pack of long patterns differ between their CPU planners.
const flat = [
  run,
  data('P1','J1','Nonuniform words','Words left after separating runs form the ordinary comparison jobs.'),
  data('P1','L1','Short patterns','Nonuniform patterns of at most 64 bytes can share a lane with two guard rows between them.'),
  data('L1','U4','Bit offsets','Each short pattern’s position in the lane sets the starting bit for its masks.'),
  choice('L2','U3','Mask reuse','Two eligible texts can use the same pattern table with independent lookups.'),
  data('U4','U3','Byte table','The prepared table supplies a row of masks for each text byte.'),
  matches, bounds, differences, distance,
];
const a1 = [
  ...flat,
  data('J1','P2','Band ranges','The multiblock scan compares the text’s byte range with the entire band’s range.'),
  skip('P2','Disjoint ranges','Nonoverlapping ranges settle each affected pair at its longer length.'),
  choice('J1','J2','Job split','The number of long texts relative to workers determines whether to separate short scans.'),
  choice('J2','L2','Pairing eligibility','Splitting the scans restricts when two equal-length texts can advance together.'),
  choice('J1','J3','Rectangle split','Spare workers can take separate packs from the tallest band.'),
  data('J3','U4','Band slice','A split rectangle needs a mask table for its assigned patterns.'),
  choice('J1','L3','Adjacent owners','Two eligible neighboring text owners can each use half of a wide pack.'),
  choice('L3','U1','Independent columns','Paired owners keep separate columns with no carry between their pairs.'),
];
const b = [
  ...flat,
  choice('J1','J3','Tile budget','The text budget limits how much work shares a full pack of long patterns.'),
  choice('J6','J1','First tiles','Worker placement decides which cores start the first tiles before claiming more work.'),
  choice('L1','L2','Pack limit','Interleaving two equal-length texts requires at most two logical packs of short patterns.'),
  data('J3','U4','Tile texts','The byte range of the assigned texts can narrow the set of masks built for a tile.'),
  choice('J1','L3','Half packs','An eligible long tile can pair two owners or split one owner’s patterns into stripes.'),
  choice('L3','U1','Stripe boundary','Only the striped layout passes a carry across lanes between the two halves.'),
];

// A2 chooses the orientation and checks runs inside the rank job, not in
// a host filter before launch. The GPU and CPU feed their diagonals differently.
const wave = [
  data('P3','P1','Run flags','The oriented pair carries a repeated-byte flag for each word into the scan.'),
  skip('P1','Run distance','The job counts matches and returns early instead of advancing the wavefront.'),
  data('P3','L4','Pattern length','The number of rows determines how many lanes have live blocks.'),
  choice('U2','L4','Block width','One block occupies a lane, so its bit width sets the number of rows per lane.'),
  choice('L4','U8','Panel capacity','Only a pattern taller than the panel needs to save carries between panels.'),
  data('L4','U3','Block index','Each lane selects its own block’s masks for the high and low halves of a byte.'),
  differences, distance,
];
const a2CPU = [
  ...wave,
  data('J4','J5','Job index','The claimed job index selects the first ranks of a strided sequence.'),
  data('J5','P3','Pair rank','Each rank identifies the words whose longer member supplies the rows.'),
  choice('P1','L5','No runs','Only non-run pairs with matching text lengths and block counts can overlap.'),
  choice('L5','U1','Scan states','Overlapping two scans requires two independent columns and carry chains.'),
  data('U3','U5','Block masks','Two half-byte lookups supply the match bits needed at each lane’s offset.'),
  data('U5','U1','Aligned masks','Lane k uses the match bits for text byte t − k, by lookup or delay.'),
  data('U8','U1','Saved carries','For patterns taller than 512 rows, the next panel reads one two-bit carry per text byte.'),
];
const a2GPU = [
  ...wave,
  data('J7','P3','Pair rank','The block index identifies the pair before the kernel chooses its orientation.'),
  matches,
];

const tiles = [
  run, disjoint,
  choice('P1','P2','Remaining pairs','Only pairs without a run need the byte-set intersection test.'),
  data('U7','U3','Tile bytes','The row and column bytes of a tile are compared directly, without a mask table.'),
  data('U3','U1','Diagonal gain','An equal byte adds two to the diagonal score; a mismatch adds one.'),
  distance,
];
const cCPU = [
  ...tiles,
  data('P2','L6','Unresolved pairs','The batch builder uses the lengths of surviving pairs to divide the vector into strips.'),
  data('L6','J5','Batch descriptors','The planner records each batch’s pair range and width for a worker to claim.'),
  data('J5','U7','Batch width','A worker uses the claimed width to place pairs and their tile strips across lanes.'),
  data('U1','U8','Tile edges','The CPU rebases outgoing score changes to fit in bytes at the next tile.'),
  data('U8','R1','Bottom edge','The final bottom-edge increments recover the distance without an absolute score grid.'),
];
const cGPU = [
  ...tiles,
  data('P2','L7','Unresolved pairs','The host partitions surviving pairs by the length of the shorter word.'),
  data('L7','J7','Large pair count','The kernel uses this boundary to distinguish block jobs from four independent warp slots.'),
  data('J7','U7','Pair descriptor','The selected slot supplies word addresses and lengths to the tile kernel.'),
  choice('L7','U7','Tile shape','A warp uses two columns per tile; a whole block uses six rows by one column.'),
  choice('U7','U8','Panel capacity','The block needs a saved row only above 768 rows, beyond the measured lists.'),
  data('U1','R1','Corner score','The last active lane subtracts the final score from the sum of the word lengths.'),
];

const packed = [
  run,
  skip('P2','Shortcut distance','Disjoint byte sets, duplicate words or a proven subsequence can settle the pair on the host.'),
  choice('P1','P2','Remaining pairs','A run already has an answer, so the host can skip further pair tests.'),
  data('P2','P3','Unresolved pairs','Only pairs not settled by the host tests need a pattern and a text.'),
  data('U4','U3','Class masks','A compact byte class selects the prepared pattern masks for that class.'),
  differences,
];
const mpCPU = [
  ...packed,
  data('P3','J1','Oriented pairs','The planner groups the chosen patterns by their common text.'),
  data('J1','J2','Text group','Each text’s patterns split into single-block and multiblock work.'),
  choice('J2','L1','Short patterns','Only single-block patterns compete for narrower lanes.'),
  choice('L1','U2','Lane width','The selected 8-, 16-, 32- or 64-bit lane sets the short pattern’s block width.'),
  choice('U2','L6','Pack capacity','One pattern occupies each lane, so narrower lanes fit more pairs in a vector.'),
  choice('L6','J5','Batch capacity','A flat batch holds up to eight packs, while a tall batch holds one.'),
  data('J5','J4','Batch list','Each scheduled frame identifies one batch of patterns sharing a text.'),
  data('J4','U3','Mask offset','The claimed batch identifies its part of the mask table.'),
  choice('U2','U4','Mask width','Each row of the dense table uses the block width chosen for its patterns.'),
  choice('J2','U6','Bounded height','Tall batches of up to 20 blocks can restrict the scan to reachable blocks.'),
  choice('J2','U8','Panel fallback','Above 20 blocks the CPU uses four-block panels, beyond the measured lists.'),
  matches, bounds, distance,
];

// PR #9: chooseConfig selects group width and blocks per lane together.
// The host buckets that layout before device code indexes the resulting wave.
const mpGPU = [
  ...packed,
  data('P3','L7','Text length','The shorter word supplies the text length for the fast path’s packing test.'),
  choice('L7','L6','Packing limit','A text above 64 bytes takes a full warp; shorter texts may share one.'),
  data('P3','U2','Pattern length','The longer word needs one 32-bit block for each group of up to 32 rows.'),
  data('U2','L4','Block count','The planner must fit all the pattern blocks into the lanes assigned to this pair.'),
  choice('L6','L4','Group capacity','Group width and blocks per lane are chosen together, not by sending work between pairs.'),
  data('L6','J1','Group width','A group of g lanes leaves room for 32 ÷ g independent pairs in a CUDA warp.'),
  data('L4','J1','Blocks per lane','The host groups pairs with the same layout into waves, ordered by text length.'),
  data('J1','J7','Wave slots','The warp selects a wave and each lane group looks up its own pair index.'),
  data('J7','U5','Pair descriptor','The selected descriptor points to the text and masks for that group.'),
  data('J1','U4','Pattern indices','On a plan rebuild, regular waves identify which patterns need device mask tables.'),
  data('U3','U5','Mask table','Each lane looks up the class of its own text byte at the staggered offset.'),
  data('U5','U1','Match bits','At tick t, lane k in the group updates its blocks with matches for byte t − k.'),
  choice('L4','U1','Carry boundary','A carry stays local between a lane’s blocks and crosses only to the next lane of the same pair.'),
  choice('L6','R1','Reduction width','Only lanes assigned to the same pair combine their final counts.'),
  data('R1','R2','Indexed scores','The first lane writes its group’s distance by pair index for the host to gather.'),
];

export function linksFor(route, gpu) {
  if (gpu) return {a2:a2GPU, c:cGPU, mp:mpGPU}[route] || [];
  return {a1, b, a2:a2CPU, c:cCPU, mp:mpCPU}[route] || [];
}
