// node bench/solver_trace/collect.mjs cases > cases.txt
// node bench/solver_trace/collect.mjs collect DIRECTORY > docs/map/captures.json
// DIRECTORY/{0,1,2}/{serial,omp,cuda}.jsonl: one probe report per input list.
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {readFileSync} from 'node:fs';
import {join} from 'node:path';
import {fileURLToPath} from 'node:url';
import {exampleList, examples, machines} from '../../docs/map/model.js';

const [action, root] = process.argv.slice(2);
const lists = Object.fromEntries(Object.keys(examples).map(key => [key, exampleList(key)]));
const cases = Object.entries(lists).map(([k, words]) => [k, words.length, ...words].join(' ') + '\n').join('');
const sha = bytes => createHash('sha256').update(bytes).digest('hex');
if (action === 'cases' && !root) {
  process.stdout.write(cases);
} else if (action === 'collect' && root) {
  const site = new URL('../../docs/map/', import.meta.url);
  const sourceSha256 = sha(readFileSync(new URL('levenshtein.cpp', site)));
  const probeSha256 = sha(execFileSync('python3', [fileURLToPath(new URL('instrument.py', import.meta.url))]));
  const pinned = JSON.parse(readFileSync(new URL('measurements.json', site), 'utf8'));
  assert.equal(sourceSha256, pinned.sha256, 'Solver differs from measured E7 source');
  const targets = {};
  for (const [host, machine] of machines.entries()) {
    const manifest = readFileSync(join(root, String(host), 'inputs.sha256'), 'utf8').trim().split(/\r?\n/);
    assert.ok(manifest.includes(probeSha256 + '  probe.cpp') && manifest.includes(sha(cases) + '  cases.txt'),
              machine.name + ': different probe or inputs');
    for (const [mode, backend] of ['serial', 'omp', 'cuda'].entries()) {
      const file = join(root, String(host), backend + '.jsonl');
      const captures = {};
      for (const line of readFileSync(file, 'utf8').trim().split(/\r?\n/)) {
        const {case: key, ...capture} = JSON.parse(line);
        assert.ok(Object.hasOwn(lists, key), file + ': unknown case ' + key);
        assert.ok(!Object.hasOwn(captures, key), file + ': duplicate case ' + key);
        captures[key] = capture;
      }
      assert.deepEqual(Object.keys(captures).sort(), Object.keys(lists).sort(), file);
      targets[machine.ids[mode]] = captures;
    }
  }
  console.log(JSON.stringify({sourceSha256, probeSha256, examples: lists, targets}));
} else {
  throw Error('Expected: cases | collect DIRECTORY');
}
