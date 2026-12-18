import {machines, targets, modes} from './model.js';

const lists = {standard:'Standard', short:'Short words', mixed:'Mixed lengths'};
const inputs = {words:'Original bytes', letters:'Random letters'};
const origins = {
  standard:'The 72-word benchmark list.',
  short:'Distinct words sampled from project prose.',
  mixed:'Independent lowercase strings of varying lengths.'
};
const colors = ['#315de5', '#008574', '#8454c5'];
const count = n => n.toLocaleString('en-US');
const time = n => n.toFixed(2);
const download = (name, label) => `<a href="map/evidence/${name}.tsv" download>${label} ↓</a>`;

function switches(key, label, options, value) {
  return `<div class="mt-switch" role="group" aria-label="${label}">${Object.entries(options).map(([id, name]) =>
    `<button data-${key}="${id}" aria-pressed="${id===value}">${name}</button>`).join('')}</div>`;
}

function reading(data, selected, list, input, id, max) {
  const target = targets[id], record = data.targets[id];
  const timing = record.times[list][input];
  const name = target.gpu ? target.name : `${target.workers} worker${target.workers===1?'':'s'}`;
  const label = `${target.name}, ${modes[target.mode]}`;
  const active = selected === id;
  return `<div class="mt-cell" style="--mode:${colors[target.mode]}">
    <button class="mt-time${active?' mt-current':''}" data-target="${id}" title="Open ${label} in Explorer"
      aria-label="${label}, ${time(timing.us)} microseconds. Open in Explorer"${active?' aria-current="true"':''}>
      <span class="mt-context">${name}</span>
      <span class="mt-val"><b>${time(timing.us)}</b> µs</span>
      <span class="mt-go" aria-hidden="true">${active?'Selected ':''}↗</span>
      <span class="mt-bar" aria-hidden="true"><i style="width:${100*timing.us/max}%"></i></span>
    </button>
    <details>
      <summary aria-label="${label}: ${timing.rounds} round medians">${timing.rounds} rounds</summary>
      <div class="mt-detail">
        <b>Round medians · µs</b>
        <div class="mt-samples">${timing.samples.map((v,i)=>`<span title="Round ${i+1}">${v.toFixed(3)}</span>`).join('')}</div>
        Median: <strong>${timing.us} µs</strong>
        ${timing.note?`<p>${timing.note}</p>`:''}
        <a href="${timing.source}" download>Download rounds ↓</a>
      </div>
    </details>
  </div>`;
}

// Coverage is a forced-width serial experiment. It does not describe the
// OpenMP work queue, GPU dispatch, or the pair being animated in Flight.
function coverage(data, list, input) {
  const routes = [
    ['runs','Repeated byte','#2e5ad1'], ['packed','Packed rows','#008574'],
    ['plain','Plain columns','#8462c9'], ['eligible','Clipped columns','#d68012'],
    ['staged','Two stages','#c24c81'], ['disjoint','Disjoint ranges','#5181a0']
  ];
  const rows = [8,2].map(w=>data.coverage[w][list][input]);
  return `<section class="mt-panel">
    <h2>Which paths ran?</h2>
    <p>Pairs counted in a separate serial check at two logical SIMD widths. These are counts, not time shares.</p>
    <div class="mt-mixes">${rows.map((row,i)=>`
      <div><b>${i?'Width 2 · GB10':'Width 8 · x86'}</b>
        <div class="mt-stack" aria-hidden="true">${routes.map(([key,title,color])=>
          `<span title="${title}: ${count(row[key])}" style="background:${color};flex:${row[key]}"></span>`).join('')}</div>
      </div>`).join('')}</div>
    <table><thead><tr><th>Path</th><th>Width 8</th><th>Width 2</th></tr></thead>
      <tbody>${routes.filter(([key])=>rows.some(row=>row[key])).map(([key,title,color])=>`
        <tr><th scope="row"><i style="background:${color}"></i>${title}</th>
          ${rows.map(row=>`<td>${count(row[key])}</td>`).join('')}</tr>`).join('')}</tbody></table>
    <p>${list==='standard'?`Clipped pairs use paired tiles at width 8 and narrow tiles at width 2. The cap tightened ${rows[0].tightened} and ${rows[1].tightened} times, respectively.`:
      'No pair reaches the pruning checks at either width.'}</p>
    ${download('work','Path counts')}
  </section>`;
}

function policy(data, list, input) {
  const entries = machines.flatMap(machine=>machine.ids.flatMap(id=>{
    const row = data.targets[id].policy[list]?.[input];
    return row ? [{name:machine.device==='gb10'?'GB10':machine.device==='ryzen'?'Ryzen':'i9',target:targets[id],row}] : [];
  }));
  return `<section class="mt-panel">
    <h2>What does pruning save?</h2>
    <p>Each row tests three settings in one CPU build: no clipping, a fixed cost cap, or a cap that tightens as the scan progresses. Times are µs per list.</p>
    <table class="mt-policy">
      <thead><tr><th>CPU · workers</th><th>Off</th><th>Fixed</th><th>Adaptive</th></tr></thead>
      <tbody>${entries.map(({name,target,row})=>`<tr>
        <th scope="row">${name} · ${target.workers}</th>
        <td>${time(row.none)}</td><td>${time(row.fixed)}</td><td>${time(row.adaptive)}</td>
      </tr>`).join('')}</tbody>
    </table>
    <p>${list==='standard'?'The probe reads block boundaries to skip later work. Compare the times within each row; team timings can be noisy, particularly on GB10.':
      'These pairs never invoke clipping. The small differences are a control for measurement noise. Only single-worker trials were recorded here.'}</p>
    <details><summary>How to read this control</summary>
      <p>The switch runs before the same function on every call. This holds code layout constant. These ${entries[0].row.rounds}-round medians are separate from the builds above. The TSV includes a duplicate fixed-cap control.</p>
    </details>
    ${download('policy','Pruning controls')}
  </section>`;
}

export function times(data, path, list='standard', input='words') {
  const info = data.lists[list];
  const scale = Math.max(...machines.flatMap(m=>m.ids.map(id=>data.targets[id].times[list][input].us)));
  return `<div class="mt">
    <div class="mt-head"><h1>Whole-list timings</h1>
      <div class="mt-options">${switches('list','Benchmark list',lists,list)}${switches('input','Byte content',inputs,input)}</div>
    </div>
    <div class="mt-caption"><b>${info.words} words · ${count(info.pairs)} pairs · ${info.min}–${info.max} bytes</b>
      <span>${input==='letters'?'Seeded random letters, preserving every word length in this list.':origins[list]}</span></div>
    <section class="mt-panel mt-chart" aria-label="List-call medians">
      <div class="mt-title"><h2>Time per call <span>· lower is better</span></h2>
        <p>Choose a time to open that target in Explorer ↗</p></div>
      <div class="mt-row mt-cols" aria-hidden="true"><span>System</span>
        ${modes.map((mode,i)=>`<span><i style="background:${colors[i]}"></i>${mode}</span>`).join('')}</div>
      ${machines.map(machine=>`<div class="mt-row" role="group" aria-label="${machine.name} and ${machine.gpu}">
        <div class="mt-host"><b>${machine.name}</b><span>${machine.gpu}</span></div>
        ${machine.ids.map(id=>reading(data,path.target.id,list,input,id,scale)).join('')}
      </div>`).join('')}
      <p class="mt-foot">Each bar covers the entire list, not the example in Flight. CPU times use E7.
        GPU times use the measured E6 call; the E7 kernel has identical instruction bytes.
        ${download('unified-builds','Code hashes')}</p>
    </section>
    <div class="mt-under">${coverage(data,list,input)}${policy(data,list,input)}</div>
    <details class="mt-panel mt-method"><summary>Timing method and original tables</summary>
      <p>Each timed call follows a warm-up and returns every distance in input order. The clock includes preparation, transfers and synchronization. Pairwise checks against scalar Wagner–Fischer and releasing the result happen outside the timer.</p>
      <p>Each round takes the median of three run medians, with 51 timed calls per run. Above, the median includes all rounds in the selected series. The standard OpenMP results use eight fresh repeats, not a mixture with the initial four. GB10 occasionally stalled near 3 ms, including in the duplicate control. Library link order can change short-list timings on the i9 even when pruning is inactive.</p>
      <p>The serial coverage check forces two widths. In the counts file, <code>unified</code> denotes E7. In the separate pruning control, <code>adaptive</code> turns on the common probe. No GPU pair in these lists crosses the 1,024-row panel boundary.</p>
      <div class="mt-links">${download('unified','CPU rounds')}${download('teams','Team repeats')}${download('timings','GPU rounds')}
        ${download('builds','Timed GPU builds')}${download('unified-builds','Kernel comparison')}<a href="map/measurements.json" download>All displayed data ↓</a></div>
    </details>
  </div>`;
}
