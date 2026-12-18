const pr = 'https://github.com/electric-sheeple/levenshtein-bouncy-balls/pull/9';
export const packedSource = 'https://github.com/psychocoderHPC-bot/levenshtein-bouncy-balls/blob/bcc35ce246d4c602761aaf40b045917cae36a311/experiments/runtime/levenshtein_myers_packed.cpp';
const animation = 'https://raw.githubusercontent.com/psychocoderHPC-bot/levenshtein-bouncy-balls/c9d96e7f7e01f6eb1e15aa3c818a792da13c6d10/media/alpaka-all-systems.gif';

// A separate report, not measurements from the matched TSV. No inferred team sizes.
const reported = [
  ['AMD EPYC 7452', 'CPU', '330.7', 'A1', '353.4'],
  ['NVIDIA A30', 'CUDA', '62.4', 'final', '95.9'],
  ['Radeon RX 7900 XTX', 'HIP', '104.2', 'A2', '115.1'],
  ['Xeon Gold 6226R', 'CPU', '258.9', 'Myers', '318.4'],
  ['Tesla V100-SXM2', 'CUDA', '63.0', 'Myers', '82.1'],
  ['Intel Arc A770', 'oneAPI', '1118.1', 'blocks', '485.1']
];

export function related(link) {
  const idea = (id, name) => `<a href="${link(id)}">${id} · ${name}</a>`;
  return `<div class="heading"><div><h1>MyersPacked<span>.</span></h1>
    <p>Route MP by <a href="https://github.com/psychocoderHPC">@psychocoderHPC</a> ·
    <a href="${pr}">Pull request #9</a></p></div></div>
    <div class="prose"><h2>One experiment, several positions on the map</h2>
      <p>MyersPacked keeps the Myers bit update. Its CPU and GPU paths make different choices about what a lane holds. The explorer uses the unmodified code from PR #9 at bcc35ce.</p>
      <div class="links"><a href="#explorer?route=mp&target=ryzen-16&choice=L6">Step through CPU lanes</a>
        <a href="#explorer?route=mp&target=ada&choice=L4">Step through a GPU warp</a></div>
      <h3>Before a scan</h3>
      <p>Alongside ${idea('P1','runs')} and ${idea('P2','disjoint alphabets')}, the planner can certify duplicates and subsequences. If one word is a subsequence of the other, just insert the missing bytes. <a href="${packedSource}#L2458-L2510">Certificate pass</a></p>
      <h3>CPU · patterns across lanes</h3>
      <p>Like A1 and B, independent patterns can advance together. Unlike their fixed 64-bit blocks, the CPU can choose 8, 16, 32 or 64 bits. Compare ${idea('L1','packing')} with ${idea('U2','block width')}. <a href="${packedSource}#L1651-L1666">CPU layout</a></p>
      <h3>GPU · groups within a warp</h3>
      <p>Start from ${idea('L4','one pair across lanes')}. For short texts, a warp can instead carry several pairs, each on a group of lanes. Tall and regular tasks can run on separate queues. <a href="${packedSource}#L1277-L1299">Group planner</a> · <a href="${packedSource}#L1629-L1648">Queues</a></p>
      <h3>A new axis · what survives a call?</h3>
      <p>Reusing storage is different from reusing a plan. MyersPacked checks word lengths, order and contents before reusing cached work. That extends ${idea('U3','mask lifetime')} beyond a single list. The explorer measures both identical calls and changed inputs. On a hit, the GPU implementation also reuses computed shortcut answers. <a href="${packedSource}#L1121-L1169">GPU validation</a> · <a href="${packedSource}#L2309-L2336">CPU validation</a></p>
      <h3>Try the same timed list with two warm-ups</h3>
      <p>Look at the three GPU rows for random letters. With a <a href="#benchmarks?route=mp&input=letters&mode=changed">changed warm-up</a>, A2 beats MP on all three GPUs. With an <a href="#benchmarks?route=mp&input=letters&mode=repeat">identical warm-up</a>, MP beats A2 on all three. This compares whole calls with different amounts of reusable work, not the speed of the scan alone.</p>
      <h2>Separately reported results</h2>
      <p>These are the author's medians in µs for the 72 words, not our matched runs. The comparison is the fastest <em>other</em> entry on that same system. The report does not specify CPU worker counts.</p>
      <div class="table-wrap"><table><thead><tr><th>System</th><th>Backend</th><th>MyersPacked</th><th>Other entry</th><th>Other time</th></tr></thead>
      <tbody>${reported.map(([machine,backend,a,other,b])=>`<tr><th scope="row">${machine}</th><td>${backend}</td>
        <td class="${+a<+b?'winner':''}">${a}</td><td>${other}</td><td class="${+a>+b?'winner':''}">${b}</td></tr>`).join('')}</tbody></table></div>
      <p>The report notes an A2 build failure on V100 and an integer square-root workaround for <code>blocks</code> and <code>final</code> on Arc. The animation uses log-compressed motion; read the labels for times.</p>
      <div class="links"><a href="${pr}">Original report</a><a href="${animation}">Author’s animation (GIF)</a><a href="${packedSource}">Source at bcc35ce</a></div>
    </div>`;
}

export function method(source) {
  return `<div class="heading"><div><h1>How to read the map<span>.</span></h1>
    <p>Different ways to divide the work. The same exact answer.</p></div></div>
    <div class="prose"><h2>From two words to one distance</h2>
    <p>The distance is the fewest single-byte insertions, deletions and substitutions that turn one word into another. A matrix cell records the distance between two prefixes. It depends on the cell above, the one to its left and the diagonal neighbor.</p>
    <p>There are 2,556 independent pairs of 72 words. Inside a pair, the dependencies are real. Use the stage buttons to see how to avoid a matrix, assign a job, advance a lane and read out a distance. Each ball marks work in an illustrative example, not a measured processor cycle.</p>
    <h3>What each lane holds</h3>
    <p>A lane is one position in a CPU vector or one thread in a GPU warp. A1 and B usually advance different pairs in different lanes. A2 staggers blocks of rows from one pair. C advances strips of numeric tiles instead of using the Myers bit update. MyersPacked (MP) groups patterns by lane width on CPU and can divide one GPU warp between several pairs. Results always return to the original pair order.</p>
    <p>The hardware drawing is a functional schematic. It shows which resources a decision involves, not measured utilization or a physical floorplan. CPU worker boxes reflect team size. GPU warps are illustrative. GB10 uses X925s for one or ten workers and X925s first in the mixed team of twenty.</p>
    <h2>What the clock measures</h2>
    <p>One time is one complete list call: allocation, preparation, transfers, kernels, synchronization and result writes. File input, checking and release are outside the timer. Every timed call is checked against the C reference. Random letters keep the same lengths but change the opportunities for shortcuts.</p>
    <p>The five-route table uses the median of three run medians per round, then the median across rounds. Each run has 51 timed passes, each preceded by a warm-up. Each protocol has four rounds, including a duplicate of MyersPacked as a noise check. One CPU worker still uses OpenMP.</p>
    <h3>Why two warm-ups?</h3>
    <p><strong>Changed list:</strong> before each timed call the driver checks a warm-up with every word’s bytes reversed. The order of words, lengths and pair distances stay the same, but the contents differ. This invalidates MyersPacked’s last-input plan without restarting the process or clearing hardware caches.</p>
    <p><strong>Same list:</strong> the usual warm-up and timed calls use identical bytes. On a hit MP can reuse prepared batches and masks. The GPU path also reuses stored shortcut distances. These are repeat-call timings, not entries under the GPU race’s no-retained-distance rule. Both modes time the original list, check every answer, and run every route with the same warm-up policy.</p>
    <p>MP is the unchanged <a href="${packedSource}">PR #9 source</a>. Grey choices lack a direct counterpart on the selected backend. Mapped choices describe the code, not independently timed switches. <a href="${source('results/myers-packed/README.md')}">Reproduce both measurements</a>.</p>
    <h3>What changes in a probe?</h3>
    <p>A controlled comparison changes one setting, which can have several consequences. Combined changes compare bundles. A work count describes the algorithm without assigning a speedup. The probe selector labels the actual target and implementation: if the selected combination was never measured, a separately labeled example appears instead. Do not add effects or use them to predict an unmeasured runtime.</p>
    <p>The A2 choices use earlier CPU and GPU baselines. C was tuned on Ryzen and Ada, then run unchanged elsewhere. The author’s separate PR report never enters our table.</p>
    <div class="links">${[['Method','docs/method.md'],['Changed list','results/myers-packed/changed.tsv'],['Same list','results/myers-packed/repeat.tsv'],['Warm-up code','bench/compare.cpp#L261-L280'],['Route B','docs/multicore.md'],['A2 and C','docs/forms.md'],['Build instructions','experiments/README.md'],['Decision table','docs/algorithm-map.md']].map(([n,p])=>`<a href="${source(p)}">${n}</a>`).join('')}</div>
    <p class="muted">MyersPacked pinned at bcc35ce. Typeface: <a href="map/inter-OFL.txt">Inter, SIL OFL</a>.</p></div>`;
}
