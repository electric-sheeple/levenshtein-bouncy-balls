// Run with Node 22.7+ from the repository root: node bench/test_solver_map.mjs
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {defaultPair, examples, getPath, setCaptures, labels, rankedPaths, shapes, sourceSections, targets} from '../docs/map/model.js';
import {traffic} from '../docs/map/traffic.js';
import {parts} from '../docs/map/diagram.js';
import {chipCorners, orbit, perspective} from '../docs/map/camera.js';
import {framePanel, lesson, strip} from '../docs/map/trace.js';
import {recorded} from '../docs/map/record.js';

// Scalar Wagner–Fischer, including every prefix. No bit masks or clipping.
function reference(pattern, text) {
  const d = Array.from({length: text.length + 1}, () => new Uint32Array(pattern.length + 1));
  for (let i = 0; i <= pattern.length; ++i) d[0][i] = i;
  for (let j = 1; j <= text.length; ++j) {
    d[j][0] = j;
    for (let i = 1; i <= pattern.length; ++i)
      d[j][i] = Math.min(d[j][i - 1] + 1, d[j - 1][i] + 1,
                         d[j - 1][i - 1] + Number(pattern[i - 1] !== text[j - 1]));
  }
  return d;
}

const json = name => JSON.parse(readFileSync(new URL('../docs/map/' + name + '.json', import.meta.url)));
const captures = json('captures');
setCaptures(captures, json('measurements').sha256);
let paths = 0, frames = 0;
const kinds = new Set();
const lines = readFileSync(new URL('../docs/map/levenshtein.cpp', import.meta.url), 'utf8').trimEnd().split('\n');
const expected = new Map();
// The default group pair is paired on x86; four other cells use the two-stage pack.
const shapesByExample = { // wide CPU, narrow CPU, warp
  short: ['packed','packed','packed'], cross: ['packed','packed','wave'],
  column: ['column','column','wave'], tall: ['staged','narrow','wave'],
  group: ['paired','narrow','wave'], panel: ['dynamic','dynamic','panel'],
  run: ['run','run','run'], range: ['column','disjoint','wave']
};
for (const target of Object.values(targets)) {
  for (const key of Object.keys(examples)) for (const [ordinal, record] of captures.targets[target.id][key].pairs.entries()) {
    const path = getPath(target, key, ordinal), trace = lesson(path);
    const pair = key + '/' + ordinal, name = target.id + '/' + pair;
    if (ordinal === defaultPair(key)) {
      assert.equal(path, getPath(target, key), name);
      assert.equal(path.kind, shapesByExample[key][target.gpu ? 2 : target.device === 'gb10' ? 1 : 0], name);
    }
    assert.equal(path.record, record, name);
    assert.equal(trace.total, record.distance, name);
    const card = recorded(path);
    assert.doesNotMatch(card, /undefined|NaN|null/, name);
    assert.ok(card.includes('out[' + ordinal + '] = ' + record.distance), name);
    if (path.pairs > 1) {
      assert.equal(card.match(/data-pair="/g).length, path.pairs, name);
      assert.ok(card.includes('data-pair="' + ordinal + '" aria-pressed="true"'), name);
    }
    const {pattern, text} = path.sample;
    const d = reference(pattern, text), m = pattern.length;
    const ids = new Set(path.steps.map(s => s.id));
    assert.equal(ids.size, path.steps.length, name);
    assert.equal(rankedPaths(path)[0], path, name);
    assert.equal(Boolean(path.stripe), !path.skip, name);
    for (const s of path.steps) for (const {lines:[a,b]} of sourceSections(path,s))
      assert.ok(a > 0 && a <= b && b <= lines.length, name + ' ' + s.id);
    const links = traffic(path);
    for (const e of links.edges) {
      assert.ok((ids.has(e.from) || e.from === 'Words') && ids.has(e.to), name);
      assert.equal(links.index[e.key],e);
    }
    for (const signals of Object.values(links.hardware)) for (const e of signals)
      assert.ok(Object.hasOwn(parts,e.part) && (target.gpu || e.part !== 'host'), name);
    if (!expected.has(pair)) expected.set(pair,trace.total);
    assert.equal(trace.total, expected.get(pair), name);
    assert.deepEqual(new Set(trace.frames.map(f => f.id)), ids, name);
    assert.equal(ids.has('U2'), !path.skip, name);
    assert.equal(ids.has('U4'), path.clip, name);
    assert.equal(trace.frames.at(-1).id, 'R2', name);
    assert.equal(trace.total, d[text.length][m], name);
    if (trace.aligned) assert.equal(trace.aligned.filter(p => p.a !== p.b).length, trace.total, name);

    let last = 0;
    for (const [index, f] of trace.frames.entries()) {
      const where = name + ' frame ' + index;
      assert.ok(Object.hasOwn(labels, f.id) && f.duration > 0, where);
      assert.doesNotMatch(framePanel(trace, index) + strip(trace, index), /undefined|NaN|null/, where);
      if (f.compare) {
        assert.match(strip(trace, index), /class="reading"/, where);
        assert.ok(links.hardware[f.id].some(e => e.lookup && e.kind === 'in'), where);
      }
      if (f.id !== 'U2') continue;
      const {j, start, hits} = f;
      assert.equal(j, last + f.skipped + 1, where);
      last = j;
      assert.equal(f.byte, text[j - 1], where);
      assert.equal(f.before, d[j - 1][m], where);
      assert.equal(f.score, d[j][m], where);
      assert.equal(j + f.rises - f.falls, f.score, where);
      assert.deepEqual(trace.frames[index - 1].hits, hits, where);
      assert.deepEqual(hits, [...pattern.slice(start, start + 8)].map(c => c === f.byte), where);
      assert.deepEqual(f.changes, hits.map((_, i) => d[j][start + i + 1] - d[j][start + i]), where);
      const block = target.gpu && path.kind !== 'packed' ? 32 : 64;
      if (m >= block) assert.equal(f.carry, [3, 1, 0][1 + d[j][block] - d[j - 1][block]], where);
      if (path.kind === 'panel') assert.equal(f.seam, d[j][1024], where);
    }
    assert.equal(last, path.skip ? 0 : text.length, name);
    kinds.add(path.kind);
    frames += trace.frames.length;
    ++paths;
  }
}
assert.equal(paths, 513);
for (const id of ['ryzen-1','ryzen-16','i9-1','i9-16']) {
  const shape = i => getPath(targets[id], 'group', i).kind;
  const ordinals = Array.from({length: 36}, (_, i) => i);
  assert.deepEqual(ordinals.filter(i => shape(i) === 'staged'), [7, 14, 20, 25]);
  assert.equal(ordinals.filter(i => shape(i) === 'paired').length, 32);
}
assert.deepEqual(kinds, new Set(Object.keys(shapes)));

// In Flight a unit square facing the eye must stay square and the same size
// through an orbit, even on a wide or tall viewport. Only depth scales it.
const close = (a,b) => assert.ok(Math.abs(a-b) < 1e-9, a + ' != ' + b);
for (const [w,h] of [[1037,649],[390,501]]) {
  const view = {x: 0, y: 4, z: -1, distance: 27, panX: .1, panY: -.05, zoom: 1.2};
  const front = orbit({...view, yaw: 0, pitch: 0}, w, h);
  const pivot = front.project(view.x, view.y, view.z);
  for (const yaw of [-1.23, 0, .18, 1.23]) for (const pitch of [.26, .37, .68]) {
    const camera = orbit({...view, yaw, pitch}, w, h);
    const a = Math.sin(yaw), b = Math.cos(yaw), c = Math.sin(pitch), d = Math.cos(pitch);
    for (const depth of [-2, 0, 2]) {
      const factor = view.distance / (view.distance - depth);
      for (const [right, up] of [[0,0],[1,0],[0,1],[1,1]]) {
        const r = depth*d - up*c;
        const p = camera.project(view.x + right*b + r*a, view.y + up*d + depth*c, view.z - right*a + r*b);
        close(p.s, factor);
        close(p.x, pivot.x + right*front.scale*factor);
        close(p.y, pivot.y - up*front.scale*factor);
      }
    }
  }
}

// Explorer keeps the separate, fitted chip thumbnail.
const viewport = {w: 600, h: 320, cx: 300, cy: 160};
const {project} = perspective({yaw: 0, pitch: 0, distance: 10}, chipCorners, viewport);
const span = z => project(2, 0, z).x - project(-2, 0, z).x;
assert.ok(Math.abs(span(2) / span(-2) - 1.5) < 1e-10);
for (const yaw of [-1.23, 0, 0.25, 1.23]) {
  const camera = perspective({yaw, pitch: 0.6, distance: 11.5}, chipCorners, viewport);
  for (const p of chipCorners) {
    const {x, y} = camera.project(...p);
    assert.ok(x >= -1e-9 && x <= viewport.w + 1e-9 && y >= -1e-9 && y <= viewport.h + 1e-9);
  }
}
console.log(`Verified ${paths} paths and ${frames} trace frames across ${kinds.size} scan shapes.`);
