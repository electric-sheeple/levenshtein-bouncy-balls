// Node 22.7+: node bench/solver_trace/check.mjs [partial-captures.json]
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {readFileSync} from 'node:fs';
import {exampleList, examples, targets} from '../../docs/map/model.js';

const site = new URL('../../docs/map/', import.meta.url);
const file = process.argv[2];
const data = JSON.parse(readFileSync(file ?? new URL('captures.json', site), 'utf8'));
const source = readFileSync(new URL('levenshtein.cpp', site));
assert.equal(data.sourceSha256, createHash('sha256').update(source).digest('hex'), 'Wrong solver');
const keys = obj => Object.keys(obj).sort();
assert.ok(keys(data.targets).length);
if (!file) assert.deepEqual(keys(data.targets), keys(targets));
assert.deepEqual(keys(data.examples), keys(examples));
for (const key of keys(examples)) assert.deepEqual(data.examples[key], exampleList(key), key + ' inputs');

// Scalar Wagner–Fischer. Freeze differences outside a recorded rectangle:
// +1 at the near boundary for each step, +1 per row beyond the far edge.
const initial = y => Uint32Array.from({length: y.length + 1}, (_, j) => j);
function sweep(x, y, d, first, end, lo, hi) {
  for (let j = 0; j < lo; ++j) d[j] += end - first;
  for (let i = first; i < end; ++i) {
    let diag = d[lo]++;
    for (let j = lo; j < hi; ++j) {
      const up = d[j + 1];
      d[j + 1] = Math.min(up + 1, d[j] + 1, diag + (x[i] !== y[j]));
      diag = up;
    }
  }
  for (let j = hi; j < y.length; ++j) d[j + 1] = d[j] + 1;
  return d.at(-1);
}

function checkSections(p, pattern, text, gpu, where, bounds) {
  const {route, sections, placement, schedule} = p;
  if (route === 'run' || route === 'range') {
    assert.deepEqual([placement, schedule, sections], [null, null, []], where);
    if (route === 'run') assert.equal(new Set(pattern).size, 1, where);
    else assert.ok(!gpu && ![...text].some(c => pattern.includes(c)), where);
    return;
  }
  const staged = route === 'staged', warp = staged && gpu;
  assert.ok(['row', 'columns', 'staged'].includes(route) && sections.length, where);
  assert.equal(route === 'row', pattern.length <= 64, where);
  assert.equal(placement.workers, warp ? 32 : 1, where);
  assert.equal(placement.local_stages, staged && !gpu ? 2 : 1, where);
  assert.ok(placement.streams === 1 || (placement.streams === 2 && !staged), where);
  assert.equal(p.bits, warp ? 32 : 64, where);
  assert.equal(schedule.delay, warp ? 1 : staged ? 2 : 0, where);
  assert.equal(schedule.unroll, warp ? 32 : staged ? 1 : 2, where);
  assert.deepEqual(sections[0].slice(4, 6), [placement.blocks, schedule.bytes], where);
  assert.equal(placement.slots > 0, route === 'row', where);

  // CPU sections advance text; panels advance pattern. The other axis is clipped.
  const [x, y] = staged ? [pattern, text] : [text, pattern];
  const m = x.length, n = y.length, d = initial(y);
  let at = 0, prevLo = 0, prevHi = 0, prevCap = Infinity, bound = n;
  for (const [k, section] of sections.entries()) {
    assert.ok(section.length === 8 && section.every(Number.isSafeInteger), where);
    const [r0, r1, t0, t1, blocks, bytes, cap, drain] = section;
    const [first, end, lo, hi] = staged ? [r0, Math.min(m, r1), t0, t1] : [t0, t1, r0, Math.min(n, r1)];
    assert.ok(first === at && first < end && end <= m && 0 <= lo && lo < hi && hi <= n, where);
    assert.ok(bytes > 0 && (t1 - t0) % bytes === 0 && blocks >= 0, where);
    if (warp) assert.equal(r1, Math.min(m, r0 + 1024), where);
    else if (blocks) assert.equal(r1 - r0, blocks * p.bits * placement.local_stages, where);
    else assert.equal(bytes, 1, where);
    assert.equal(drain, warp ? Math.floor((end - first - 1) / 32) : schedule.delay, where);
    if (cap) {
      assert.ok(p.distance <= cap && cap <= prevCap && lo >= prevLo && hi >= prevHi, where);
      prevCap = cap;
    }
    if (bounds) {
      // The equal-length square fills every lane. At each nearest complete
      // block, complete each scalar prefix by paying for the longer suffix.
      const probe = Math.round(first / 64) * 64;
      const step = bounds[k] ??= {cap, worst: 0};
      assert.equal(cap, step.cap, where);
      step.worst = Math.max(step.worst, d[probe] + Math.max(m - first, n - probe));
    }
    if (warp && m > 1024) {
      // Scan the length-only lower bound; don't reuse Corridor's inverse formulas.
      const cost = (i, j) => Math.abs(i - j) + Math.abs((m - i) - (n - j));
      let a = 0, b = n;
      while (cost(first, a) > bound) ++a;
      while (cost(end, b) > bound) --b;
      assert.deepEqual([lo, hi, cap], [a, Math.max(prevHi, b), bound], where);
      assert.ok(lo <= prevHi, where);
    }
    sweep(x, y, d, first, end, lo, hi);
    if (warp && end < m) bound = Math.min(bound, d[n - (m - end)] + m - end);
    at = end;
    prevLo = lo;
    prevHi = hi;
  }
  assert.equal(at, m, where);
  assert.equal(d.at(-1), p.distance, where + ' clipped replay');
}

function checkLanes(p, c, target, pattern, where) {
  const {gpu, lanes} = target;
  assert.equal(p.lanes, !p.placement ? 0 : gpu ? 1 : lanes, where);
  assert.equal(p.split, gpu && p.route === 'staged', where);
  assert.equal(p.compare, c.width === 8 && ['columns', 'staged'].includes(p.route), where);
  assert.equal(p.maskCount === 0, p.route === 'run' || p.hit, where);
  if (p.hit) assert.ok(c.width === 2 && c.blocks <= 2 && p.job >= c.blocks, where);
  if (p.split) assert.equal(p.maskCount, c.threads, where);
  // makeIdxMap is block-strided. Score positions are a different space:
  // contributing SIMD elements on the CPU or occupied stages in a warp.
  assert.equal(p.maskLanes.length, p.maskCount, where);
  assert.ok(p.maskLanes.every((lane, i) => lane === i % c.threads), where);
  const stages = p.split ? Math.min(c.threads, Math.ceil(pattern.length / p.bits))
                         : p.placement?.local_stages ?? 0;
  assert.equal(p.positions.length, stages, where);
  assert.equal(new Set(p.positions).size, stages, where);
  assert.ok(p.positions.every(i => Number.isInteger(i) && i >= 0 && i < (gpu ? c.threads : lanes)), where);
  if (p.split) assert.ok(p.positions.every((lane, i) => lane === i), where);
  if (!gpu && stages === 2) assert.equal(p.positions[1] - p.positions[0], lanes / 2, where);
}

let lists = 0, pairs = 0;
for (const [id, captures] of Object.entries(data.targets)) {
  assert.ok(Object.hasOwn(targets, id), id);
  const {gpu, workers, lanes} = targets[id];
  assert.deepEqual(keys(captures), keys(examples), id);
  for (const [key, c] of Object.entries(captures)) {
    const words = data.examples[key], name = id + '/' + key;
    const long = words.filter(w => w.length > 64 && (gpu || new Set(w).size > 1)).length;
    const short = words.length - long;
    const grid = long * (long - 1) / 2 + long * short + Math.max(0, short - 1);
    assert.equal(c.cut, long, name);
    assert.equal(c.threads, gpu ? 32 : 1, name);
    assert.equal(c.blocks, gpu ? grid : Math.min(workers, c.tiles), name);
    assert.equal(c.width, gpu ? 0 : lanes === 4 ? 2 : lanes, name);
    const claimed = new Map();
    let rank = 0;
    for (let i = 0; i < words.length; ++i) for (let j = i + 1; j < words.length; ++j) {
      const where = name + ' pair ' + i + ',' + j;
      const p = c.pairs[rank++], {pattern, text, job, worker, lane} = p;
      assert.deepEqual([Math.min(pattern, text), Math.max(pattern, text)], [i, j], where);
      const x = words[i], y = words[j];
      assert.equal(p.distance, sweep(x, y, initial(y), 0, x.length, 0, y.length), where);
      assert.ok([pattern, text, job, worker, lane].every(Number.isSafeInteger), where);
      assert.equal(typeof p.circular, 'boolean', where);
      if (p.circular) assert.ok(Math.min(x.length, y.length) > 64, where);
      if (gpu || key === 'group') assert.equal(p.circular, Math.min(x.length, y.length) > 64, where);
      assert.ok(job >= 0 && job < (gpu ? grid : c.tiles) && worker >= 0 && worker < c.blocks, where);
      assert.ok(lane >= 0 && lane < c.threads, where);
      if (job < c.blocks) assert.equal(worker, job, where);
      if (!claimed.has(job)) claimed.set(job, {worker, bounds: []});
      const claim = claimed.get(job);
      assert.equal(worker, claim.worker, where);
      checkLanes(p, c, targets[id], words[pattern], where);
      const full = key === 'group' && p.route === 'columns';
      checkSections(p, words[pattern], words[text], gpu, where, full && claim.bounds);
    }
    assert.equal(claimed.size, gpu ? grid : c.tiles, name);
    for (const {bounds} of claimed.values()) {
      let limit = words[0].length;
      for (const {cap, worst} of bounds) {
        limit = Math.min(limit, worst);
        assert.equal(cap, limit, name + ' common pack bound');
      }
    }
    assert.equal(c.pairs.length, rank, name);
    ++lists;
    pairs += rank;
  }
}
console.log(`Verified ${lists} captures and ${pairs} pair scores, including scalar replay of recorded sections.`);
