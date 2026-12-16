import { choices } from './choices.js';
import { packed } from './packed.js';
import { scene, hardware, partName } from './diagram.js';
import { method, related, packedSource } from './notes.js';
import { createFlight } from './flight.js';

const $ = s => document.querySelector(s);
const main = $('#main');
const root = 'https://github.com/electric-sheeple/levenshtein-bouncy-balls';
const source = path => root + '/blob/eb39f00bd5ee50e8f0efc6625e5bc17d4e33af9e/' + path;
const routes = {a1: 'Pattern bands', b: 'Pair tiles', a2: 'Block wavefront', c: 'Numeric tiles', mp: 'MyersPacked'};
const stages = {P: 'Pairs', J: 'Jobs', L: 'Lanes', U: 'Update', R: 'Result'};
const devices = {
  ryzen: ['Ryzen 9 9950X3D', 1, 8, 16], i9: ['Core i9-10980XE', 1, 8, 16],
  gb10: ['GB10 · Arm CPU', 1, 10, 20], ada: ['RTX 2000E Ada'], titan: ['TITAN RTX'], 'gb10-gpu': ['GB10 GPU']
};
const targets = {};
for (const [device, [name, ...counts]] of Object.entries(devices)) {
  for (const count of counts.length ? counts : [0]) {
    const id = count ? device + '-' + count : device;
    const label = device === 'gb10' ? (count === 20 ? 'GB10 · X925 first' : 'GB10 · X925') : name;
    targets[id] = {device, name, count, label, gpu: !count, id};
  }
}
const targetTitle = t => t.label + (t.gpu ? ' · CUDA' : ' · ' + t.count + (t.count === 1 ? ' worker' : ' workers'));
const scopes = {probe: 'Controlled comparison', bundle: 'Combined changes', work: 'Work count or dependency'};
const nav = ['explorer', 'flight', 'decisions', 'benchmarks', 'related', 'method'];
const titles = ['Levenshtein, lane by lane', 'Algorithm flight', 'Decision index', 'Benchmarks', 'MyersPacked', 'How to read the map'];
const choiceById = Object.fromEntries(choices.map(c => [c.id, c]));
const fmt = n => n.toFixed(2);
const tag = id => `<span class="code route-${id}">${id.toUpperCase()}</span>`;
const option = (id, name, active) => `<option value="${id}"${active === id ? ' selected' : ''}>${name}</option>`;
const options = (values, active) => Object.entries(values).map(([v,n]) => option(v,n,active)).join('');
const cpuOnly = ['J2','J3','J4','J5','J6','L1','L2','L3','L5','L6','U4','U5','U6'];
const gpuOnly = ['J7','L7'];
const supportsRoute = (r, gpu) => !gpu || ['a2','c','mp'].includes(r);
const applicable = (c, r, gpu) => r === 'mp' ? Boolean(packed[c.id]?.[gpu ? 'gpu' : 'cpu']) :
  c.routes.includes(r) && supportsRoute(r, gpu) && !(gpu ? cpuOnly : gpuOnly).includes(c.id);
const unavailable = (c, gpu) => packed[c.id] ? (gpu ? 'CPU only' : 'GPU only') : 'Not mapped';
function forRoute(c, route, gpu) {
  const mp = packed[c.id];
  if (route !== 'mp' || !mp) return c;
  return {...c, ...mp, parts: (gpu && mp.gpuParts) || mp.parts || c.parts};
}
const icons = {
  cpu: '<rect x="5" y="5" width="14" height="14" rx="2"/><path d="M9 2v3m6-3v3M9 19v3m6-3v3M2 9h3m-3 6h3m14-6h3m-3 6h3"/><rect x="9" y="9" width="6" height="6"/>',
  next: '<path d="M7 5l9 7-9 7zM18 5v14"/>', prev: '<path d="M17 5l-9 7 9 7zM6 5v14"/>',
  play: '<path fill="currentColor" d="M7 4l12 8-12 8z"/>', pause: '<path stroke-width="4" d="M8 5v14m8-14v14"/>',
  list: '<path d="M8 6h13M8 12h13M8 18h13M3 6h.5M3 12h.5M3 18h.5"/>',
  close: '<path d="M5 5l14 14m0-14L5 19"/>',
  book: '<path d="M8 7l-5 5 5 5m8-10 5 5-5 5M14 4l-4 16"/>',
  chart: '<path d="M3 20h18M6 15V9m6 6V4m6 11v-4"/>',
  flag: '<path d="M5 21V4C10 1 14 7 20 4v10c-6 3-10-3-15 0"/>'
};
const icon = id => `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${icons[id]}</svg>`;
let data, state, current, tick, timer, feedback, flight;
const findChoice = (id, route, target) => {
  const match = c => applicable(c,route,target.gpu);
  if (Object.hasOwn(choiceById,id) && match(choiceById[id])) return id;
  const preferred = {a1:'L1', b:'L3', a2:'L4', c:target.gpu ? 'L7' : 'L6', mp:target.gpu ? 'L4' : 'L6'}[route];
  const same = choices.filter(c => match(c) && c.id[0] === id?.[0]);
  return same.find(c => c.id === preferred)?.id || same[0]?.id || preferred;
};

function readState() {
  const [section, raw] = location.hash.slice(1).split('?');
  const p = new URLSearchParams(raw);
  const target = Object.hasOwn(targets, p.get('target')) ? targets[p.get('target')] : targets['ryzen-16'];
  const requested = choiceById[p.get('choice')];
  const r = p.get('route') || requested?.routes?.find(id => supportsRoute(id,target.gpu));
  const route = Object.hasOwn(routes,r) && supportsRoute(r, target.gpu) ? r : target.gpu ? 'a2' : 'b';
  return {page: nav.includes(section) ? section : nav[0], target: target.id, route,
    choice: findChoice(p.get('choice'), route, target), mode: p.get('mode')==='repeat' ? 'repeat' : 'changed', input: p.get('input') === 'letters' ? 'letters' : 'words',
    layout: p.get('layout')==='1'?'1':'', relative: p.get('relative') === '1' ? '1' : '', probe: p.get('probe') || '', step: p.get('step') || '',
    view: section === 'flight' && p.get('view')==='tangle' ? 'tangle' : '',
    trial: section === 'flight' && /^[0-3]$/.test(p.get('trial')) ? p.get('trial') : ''};
}
function href(change) {
  const {page, ...params} = {...state, ...change};
  if (page !== 'flight') { delete params.trial; delete params.view; }
  return '#' + page + '?' + new URLSearchParams(Object.entries(params).filter(([,v]) => v !== ''));
}
function go(change, scroll = false) {
  const focus = document.activeElement;
  const restore = focus?.id || '';
  const token = ['route','stage','mode'].find(k => focus?.dataset[k]);
  history.pushState(null, '', href({probe:'',step:'', layout:'',...change}));
  render();
  if (scroll) window.scrollTo(0,0);
  else if (restore) document.getElementById(restore)?.focus({preventScroll:true});
  else if (token) document.querySelector(`[data-${token}="${focus.dataset[token]}"]`)?.focus({preventScroll:true});
}
function choiceLink(c, route = state.route, target = targets[state.target]) {
  if (!applicable(c,route,target.gpu)) {
    if (applicable(c,route,!target.gpu)) target = target.gpu ? targets['ryzen-16'] : targets.ada;
    else {
      if (!c.routes.some(r=>applicable(c,r,target.gpu))) target = target.gpu ? targets['ryzen-16'] : targets.ada;
      route = c.routes.find(r=>applicable(c,r,target.gpu));
    }
  }
  return href({page:'explorer', choice:c.id, route, target:target.id, probe:'',step:'',layout:''});
}
const inputs = () => `<label class="picker">Input<select id="input">
  ${options({words:'Words', letters:'Random letters'}, state.input)}</select></label>`;
function filters(t) {
  const workers = devices[t.device].slice(1);
  return `<div class="filters"><label class="picker">Hardware<select id="device">
    ${['CPU','GPU'].map((type,i) => `<optgroup label="${type}">${Object.entries(devices)
      .filter(([,v])=> (v.length === 1) === Boolean(i)).map(([k,[name]])=>option(k,name,t.device)).join('')}</optgroup>`).join('')}
    </select></label>
    ${t.gpu ? '' : `<label class="picker">Workers<select id="workers">${workers.map(n=>option(n,n,t.count)).join('')}</select></label>`}
    ${inputs()}</div>`;
}

function warmup() {
  const repeat = state.mode === 'repeat';
  return `<div class="warmup"><b>Warm-up</b><div role="group" aria-label="List used for warm-up">
    <button data-mode="changed" aria-pressed="${!repeat}">Changed list</button>
    <button data-mode="repeat" aria-pressed="${repeat}">Same list</button>
    </div><span>${repeat ? 'Repeat call: MP reuses its plan and, on GPU, some answers.' :
      'Reversing each word makes MP rebuild its plan.'} <a href="${href({page:'method'})}">Why?</a></span></div>`;
}

function race(t) {
  const results = data.runs[state.mode][t.id][state.input];
  const best = Math.min(...Object.keys(routes).map(r=>results[r] ?? Infinity));
  return `<div class="routes" role="group" aria-label="Select an implementation. Times per list; lower is better">
    ${Object.entries(routes).map(([r,title]) => {
      const time = results[r];
      return `<button data-route="${r}" class="route-${r}" aria-pressed="${state.route === r}" ${time ? '' : 'disabled'}>
        ${tag(r)}<span class="route-name">${title}</span>
        <span class="time">${time ? fmt(time)+' <small>µs</small>' : '<small>CPU only</small>'}</span>
        ${time === best ? `<span class="fast${time>=100?' compact':''}" title="Lowest time">${icon('flag')} Lowest</span>` : ''}</button>`;
    }).join('')}</div>`;
}

function explorer(t) {
  const r = state.route, choice = forRoute(choiceById[state.choice],r,t.gpu);
  const available = choices.filter(c => applicable(c,r,t.gpu));
  current = scene(choice, r, t, state.layout==='1');
  tick = state.step !== '' && Number.isInteger(+state.step) && +state.step >= 0 && +state.step <= current.max
    ? +state.step : current.initial;
  const group = choice.id[0];
  const width = t.gpu ? '32-thread warps' : (t.device === 'gb10' ? '128-bit' : '512-bit') + ' SIMD';
  return `<div class="heading"><div><h1>Levenshtein, lane by lane<span>.</span></h1>
    <p>Pick a route. Times cover all 2,556 pairs of 72 words.</p></div>${filters(t)}</div>
    ${warmup()}${race(t)}
    <div class="workspace route-${r}">
      <section class="algorithm" aria-label="Algorithm example">
        <div class="steps" role="group" aria-label="Algorithm stage">
          ${Object.entries(stages).map(([k, name]) =>
            `<button data-stage="${k}" aria-pressed="${k===group}" ${available.some(c=>c.id[0]===k) ? '' : 'disabled'}>${name}</button>`).join('')}
        </div>
        <div class="paper">
          <div class="plot-title"><h2>${current.title}</h2>${current.layouts
            ? `<select id="layout" aria-label="Illustrated layout">${options(current.layouts,state.layout||'0')}</select>`
            : '<span class="meta">Illustration</span>'}</div>
          <div class="scroll-plot"><svg id="plot" role="img" aria-label="${current.title}" viewBox="0 0 680 226"></svg></div>
        </div>
        <div class="playback">
          <button id="play" aria-label="Play example">${icon('play')}</button>
          <button id="prev" aria-label="Previous step">${icon('prev')}</button>
          <button id="next" aria-label="Next step">${icon('next')}</button>
          <input type="range" min="0" max="${current.max}" id="scrub" aria-label="Example step" value="${tick}">
          <output id="position" for="scrub"></output>
        </div>
        <p class="caption">${current.caption}</p>
      </section>
      <section class="hardware" aria-label="Hardware map">
        <div class="plot-title"><h2>${icon('cpu')} Hardware map</h2><span class="meta">${t.gpu?'GPU':'CPU'}</span></div>
        <p>${t.label} · ${width}</p>
        <div class="chip">${hardware(choice,t,r)}</div>
        <p class="key"><i></i>Highlighted for ${choice.id}. Select a component to explore.</p>
      </section>
    </div>
    <section class="inspect route-${r}">
      <div class="choice-pick">
        <label for="choice">${icon('list')} Decision</label>
        <select id="choice">${Object.entries(stages).map(([k,title]) => {
          const opts = (r === 'mp' ? choices : available).filter(c=>c.id[0]===k).map(c =>
            applicable(c,r,t.gpu) ? option(c.id,c.id+' · '+c.title,choice.id)
            : `<option disabled>${c.id} · ${c.title} (${unavailable(c,t.gpu)})</option>`).join('');
          return opts ? `<optgroup label="${title}">${opts}</optgroup>` : '';
        }).join('')}</select>
        ${r === 'mp' ? `<span class="muted">${available.length} of 27 mapped on ${t.gpu?'GPU':'CPU'}</span>` : ''}
        <a href="${href({page:'decisions'})}">All 27 decisions</a>
      </div>
      <div class="story">
        <div><h2>${choice.question}</h2><p>${choice.explanation}</p>
        <h3>Where hardware matters</h3><p>${choice.hardware}</p>
        <div class="links">${choice.sources.map(([label, path])=>`<a href="${r === 'mp' ? packedSource+'#'+path : source(path)}">${icon('book')}${label}</a>`).join('')}</div>
        </div><div id="evidence">${evidence(choice,t)}</div>
      </div>
    </section>
    <div class="under">Route times are medians for the full list, not animation speeds. Lower is better.
      <a href="${source(data.sources[state.mode])}">Matched TSV</a> · <a href="${href({page:'method'})}">Method</a></div>`;
}

function timingBar(label, value, max) {
  return `<div class="bar"><span>${label}</span><b>${fmt(value)} µs</b>
    <i><s style="width:${value/max*100}%"></s></i></div>`;
}

function packedEvidence(t) {
  const value = mode => data.runs[mode][t.id][state.input].mp;
  const max = Math.max(value('changed'),value('repeat'));
  return `<h3>${icon('chart')} MyersPacked · whole call</h3>
    <p>${targetTitle(t)} · ${state.input==='words'?'words':'random letters'}</p>
    ${timingBar('Changed list', value('changed'), max)}
    ${timingBar('Same list', value('repeat'), max)}
    <p>These times compare warm-ups, not a switch for this decision.
    ${t.gpu ? 'With identical input MP can reuse prepared masks and replay the host’s shortcut answers. The kernels still scan unresolved pairs.'
    : 'With identical input MP can reuse its batches, masks and shortcut metadata. It still runs the scans.'}</p>
    <div class="links"><a href="${source(data.sources.changed)}">Changed TSV</a>
      <a href="${source(data.sources.repeat)}">Same TSV</a>
      <a href="${href({page:'related'})}">@psychocoderHPC · PR #9</a></div>`;
}

function evidence(c,t) {
  if (state.route === 'mp') return packedEvidence(t);
  const list = data.probes[c.id] || [];
  if (!list.length) return `<h3>What we can count</h3><p>${c.evidence}</p>
    <p class="muted">No timing isolates this decision. The route times above include other changes.</p>`;
  const defaultRow = list.find(p => p.target===t.id && p.route===state.route) ||
    list.find(p => p.route===state.route && targets[p.target].device===t.device) ||
    list.find(p => p.route===state.route) || list[0];
  const row = list[+state.probe] && state.probe ? list[+state.probe] : defaultRow;
  const [a,b] = row[state.input];
  const diff = (b/a-1)*100;
  const bar = (label,v) => timingBar(label,v,Math.max(a,b));
  return `<div class="line"><h3>${icon('chart')} ${scopes[row.kind]}</h3>
      <span class="delta">${diff>0?'+':''}${diff.toFixed(1)}% time</span></div>
    <p>${state.input==='letters'?'<strong>Words baseline:</strong> ':''}${c.evidence}</p>
    <label class="probe-label">Probe · ${state.input==='words'?'words':'random letters'}<select id="probe">${list.map((p,i)=>
      option(i, p.route.toUpperCase()+' · '+targetTitle(targets[p.target])+
      (p.build ? ' · '+p.note : list.filter(k=>k.target===p.target && k.route===p.route).length>1 ? ' · '+(c.id==='J6'?p.after:p.before):''),list.indexOf(row))).join('')}</select></label>
    ${bar(row.before,a)}${bar(row.after,b)}
    <p class="muted">${row.target!==t.id || row.route!==state.route ? 'Separate configuration from the selected route. ' : ''}
    ${row.note || 'Earlier variants, not the matched race above.'}</p>
    <details><summary>Measurement source</summary><p>${row.rounds} round${row.rounds===1?'':'s'} · ${row.variants.map(s=>'<code>'+s+'</code>').join(' vs ')}
      ${row.build?' · '+row.build:''}</p>
      ${[row.source,row.source2].filter(Boolean).map(s=>`<a href="${source(s)}">${s}</a>`).join('<br>')}</details>`;
}

const phone = matchMedia('(max-width: 560px)');
function draw(move = false) {
  const plot = $('#plot');
  const compact = phone.matches && current.tracks;
  plot.setAttribute('viewBox', compact ? '0 0 486 226' : '0 0 680 226');
  plot.classList.toggle('tracks', !!current.tracks);
  plot.innerHTML = current.draw(tick, move && !matchMedia('(prefers-reduced-motion: reduce)').matches, compact);
  $('#scrub').value = tick;
  $('#scrub').style.setProperty('--pos', 100 * tick/current.max + '%');
  $('#plot').setAttribute('aria-label', current.title + ', step ' + tick + ' of ' + current.max + '. ' + current.caption);
  $('#position').textContent = (current.tracks ? 'Tick ' : 'Step ') + tick + ' / ' + current.max;
  $('#prev').disabled = tick === 0;
  $('#next').disabled = tick === current.max;
}
function stop() {
  clearInterval(timer);
  timer = null;
  if ($('#play')) {
    $('#play').innerHTML = icon('play');
    $('#play').setAttribute('aria-label','Play example');
  }
}
function play() {
  if (timer) { stop(); return; }
  $('#play').innerHTML = icon('pause');
  $('#play').setAttribute('aria-label','Pause example');
  const step = () => { tick = (tick+1) % (current.max+1); draw(true); };
  step();
  timer = setInterval(step, 750);
}

function decisionRows(items, route = '', target = targets[state.target]) {
  return items.map(c => {
    const mp = route === 'mp';
    const inactive = mp && !applicable(c,'mp',target.gpu);
    const question = forRoute(c,route,target.gpu).question;
    const label = inactive ? unavailable(c,target.gpu) :
      mp ? 'Mapped in source' : scopes[c.scope];
    const badges = mp ? ['mp'] : [...c.routes, ...(!route && packed[c.id] ? ['mp'] : [])];
    const body = `<span class="key-id">${c.id}</span>
      <span class="decision-name"><b>${c.title}</b><span>${question}</span></span>
      <span class="tags">${badges.map(tag).join('')}</span><span class="scope">${label}</span>`;
    const linkRoute = route || c.routes.find(r=>applicable(c,r,target.gpu)) || c.routes[0];
    return inactive ? `<div class="decision inactive" aria-disabled="true">${body}</div>`
      : `<a href="${choiceLink(c,linkRoute,target)}" class="decision">${body}</a>`;
  }).join('');
}
function decisions() {
  const mp = state.route === 'mp';
  return `<div class="heading"><div><h1>Decision index<span>.</span></h1>
    <p>Open any choice to see the algorithm, hardware and evidence together.</p></div></div>
    <div class="tools"><input type="search" id="search" placeholder="Search 27 decisions" aria-label="Search decisions">
      <select id="filter-route" aria-label="Filter by route"><option value="">All routes</option>
      ${Object.entries(routes).map(([k,n])=>option(k,k.toUpperCase()+' · '+n,mp?'mp':'')).join('')}</select>
      <select id="filter-scope" aria-label="Filter by evidence"><option value="">All evidence</option>${options(scopes)}</select>
      <select id="filter-backend" aria-label="MyersPacked backend">${options({cpu:'MP · CPU',gpu:'MP · GPU'},targets[state.target].gpu?'gpu':'cpu')}</select>
    </div><div id="catalog"></div>`;
}
function filter() {
  const term = $('#search').value.toLowerCase().trim(), r = $('#filter-route').value, mp = r === 'mp';
  const scope = $('#filter-scope').value, gpu = $('#filter-backend').value === 'gpu';
  $('#filter-scope').hidden = mp;
  $('#filter-backend').hidden = !mp;
  const selected = targets[state.target];
  const target = !mp || selected.gpu === gpu ? selected : gpu ? targets.ada : targets['ryzen-16'];
  const matches = choices.filter(c => {
    if (!mp && ((r && !c.routes.includes(r)) || (scope && scope!==c.scope))) return false;
    const item = forRoute(c,r,gpu);
    return [c.id,c.title,item.question,item.explanation,item.hardware,...item.parts,mp ? '' : c.evidence]
      .join(' ').toLowerCase().includes(term);
  });
  const help = mp ? `<p class="muted">Grey decisions have no direct mapping on this backend. Active decisions describe the source, not isolated timing probes.</p>` : '';
  const groups = Object.entries(stages).map(([k,title]) => {
    const items = matches.filter(c=>c.id[0]===k);
    return items.length ? `<h2>${title}</h2><div class="directory">${decisionRows(items,r,target)}</div>` : '';
  }).join('');
  $('#catalog').innerHTML = help + (groups || '<p role="status">No decisions match. Try another word or filter.</p>');
}
function component(id) {
  const modal = $('#components'), t = targets[state.target];
  const here = choices.filter(c=>applicable(c,state.route,t.gpu) && forRoute(c,state.route,t.gpu).parts.includes(id));
  const mp = state.route === 'mp';
  const other = choices.filter(c=>c.parts.includes(id) && !applicable(c,state.route,t.gpu) &&
    (mp || c.routes.some(r=>applicable(c,r,t.gpu))));
  modal.innerHTML = `<div class="line"><h2 id="component-title">${partName(id,t.gpu)}</h2>
      <button id="close" aria-label="Close">${icon('close')}</button></div>
    <p>Select a decision to highlight its stage and the parts it uses.</p>
    ${here.length ? '<h3>On route '+state.route.toUpperCase()+'</h3>'+decisionRows(here,state.route) : ''}
    ${other.length ? (mp ? '<h3>Not mapped on this backend</h3>'+decisionRows(other,'mp')
      : '<h3>On other routes</h3>'+decisionRows(other)) : ''}`;
  if (timer) stop();
  modal.showModal();
  modal.scrollTop = 0;
  $('#close').onclick = () => modal.close();
}

function benchmarks() {
  const relative = state.relative;
  const cols = [...Object.keys(routes),'final'];
  const times = Object.values(targets).map(t => {
    const run = data.runs[state.mode][t.id][state.input];
    const best = Math.min(...cols.map(r=>run[r] || Infinity));
    const cells = cols.map(r=>{
      if (!run[r]) return '<td>—</td>';
      const content = relative ? fmt(run[r]/best)+'×' : fmt(run[r]);
      const value = r === 'final' ? content : `<a href="${href({page:'explorer',target:t.id,route:r,choice:findChoice('L',r,t),probe:'',step:'',layout:''})}">${content}</a>`;
      return `<td class="${run[r] === best?'winner':''}">${value}</td>`;
    }).join('');
    return `<tr><th scope="row">${t.label}</th><td>${t.count || 'CUDA'}</td>${cells}</tr>`;
  }).join('');
  return `<div class="heading"><div><h1>Benchmarks<span>.</span></h1>
    <p>One call, all 2,556 pairs. Select a route time to open it in the explorer.</p></div>
    <div class="filters"><label class="picker">Display<select id="unit">${options({'':'Time (µs)','1':'Time / best'},relative)}</select></label>${inputs()}</div></div>
    ${warmup()}<div class="table-wrap"><table><thead><tr><th>Hardware</th><th>Workers</th>${cols.map(r=>'<th>'+(routes[r]?tag(r):'final')+'</th>').join('')}</tr></thead>
    <tbody>${times}</tbody></table></div>
    <div class="under">Highlighted: lowest median in the row, including the standalone program (final). Dashes mean no GPU implementation.
      <a href="${source(data.sources[state.mode])}">Matched TSV</a></div>
    <div class="prose"><h2>What did the warm-up change?</h2>
      <p>Switch between the two warm-ups. The timed input is identical. The changed-list warm-up invalidates MyersPacked’s plan. Same-list results include reuse of GPU shortcut answers and are not GPU race entries.</p>
      <h2>How much code is shared?</h2>
      <p>The original four routes have no separate single-thread solvers. These are nonblank, noncomment lines, not minimum costs. MP uses the runtime dispatcher and has not been partitioned on the same basis.</p>
      <div class="table-wrap"><table><thead><tr><th>Route</th><th>Shared</th><th>CPU</th><th>OpenMP only</th><th>GPU</th><th>Total</th></tr></thead>
      <tbody>${[['A1','—',617,0,'—',617],['B','—',546,0,'—',546],['A2',247,159,3,57,466],['C',115,120,0,120,355],['final',94,370,0,156,620]].map(row=>'<tr>'+row.map(x=>'<td>'+x+'</td>').join('')+'</tr>').join('')}</tbody></table></div>
      <p>A2 shares 53% of its code, up from 15% for <code>final</code>. Its three OpenMP-only lines set a scheduling policy, even for one worker. <a href="${source('docs/algorithm-map.md#how-much-code-is-shared')}">Counting rules</a></p></div>`;
}

function render() {
  stop();
  if ($('#components').open) $('#components').close();
  state = readState();
  const t = targets[state.target];
  document.title = titles[nav.indexOf(state.page)] + ' · Bouncy Balls';
  document.querySelectorAll('nav a').forEach((a,i)=>{
    const page = nav[i];
    a.href = href({page});
    if (page === state.page) a.setAttribute('aria-current','page');
    else a.removeAttribute('aria-current');
  });
  document.body.classList.toggle('flying', state.page === 'flight');
  if (state.page === 'flight') {
    flight ??= createFlight(main, {data, targets, routes, stages, applicable, forRoute, findChoice,
      source, href, icon, navigate(change, replace) {
        history[replace ? 'replaceState' : 'pushState'](null, '', href({probe:'',step:'',layout:'',trial:'',...change}));
        render();
      }});
    flight.update(state);
    return;
  }
  flight?.destroy();
  flight = null;
  const pages = {explorer:()=>explorer(t), decisions, benchmarks,
    related:()=>related(id=>choiceLink(choiceById[id],'mp')), method:()=>method(source)};
  main.innerHTML = pages[state.page]();
  if (state.page === 'explorer') draw();
  if (state.page === 'decisions') filter();
}

function onChange(e) {
  const {id,value} = e.target, t = targets[state.target];
  if (id === 'device') {
    const counts = devices[value].slice(1);
    const count = counts.includes(t.count) ? t.count : counts.at(-1);
    const target = count ? value+'-'+count : value;
    go({target});
  }
  if (id === 'workers') go({target:t.device+'-'+value});
  if (id === 'input') go({input:value, probe:state.probe, layout:state.layout, step:state.page==='explorer'?String(tick):''});
  if (id === 'layout') go({layout:value, step:String(tick),probe:state.probe});
  if (id === 'unit') go({relative:value});
  if (id === 'choice') {
    go({choice:value});
    // Keep the new diagram in view when the selector was below the fold.
    if ($('.workspace').getBoundingClientRect().top < 0) $('.workspace').scrollIntoView();
  }
  if (id === 'probe') {
    state.probe = value;
    history.replaceState(null,'',href({}));
    $('#evidence').innerHTML = evidence(choiceById[state.choice],t);
    $('#probe').focus({preventScroll:true});
  }
}
function onClick(e) {
  const link = e.target.closest('a');
  if (link) {
    if (link.hash && link.hash===location.hash && link.origin===location.origin) window.scrollTo(0,0);
    if (link.className==='skip') { e.preventDefault(); main.focus(); return; }
    if (link.closest('dialog')) $('#components').close();
    return;
  }
  const b = e.target.closest('button,[data-part]');
  if (!b) return;
  const {route,stage,part,mode} = b.dataset;
  if (mode) go({mode,probe:state.probe,layout:state.layout,step:state.page==='explorer'?String(tick):''});
  if (route) {
    const t = targets[state.target];
    const choice = state.choice[0] === 'L' ? findChoice('L',route,t) : findChoice(state.choice,route,t);
    go({route,choice});
  }
  if (stage && state.choice[0] !== stage) go({choice:findChoice(stage,state.route,targets[state.target])});
  if (part) component(part);
  if (b.id === 'play') play();
  if (b.id === 'next' || b.id === 'prev') { stop(); tick += b.id === 'next' ? 1 : -1; draw(b.id === 'next'); }
}
$('#copy').onclick = async () => {
  const view = flight ? flight.snapshot() : state.page === 'explorer' ? {step:String(tick)} : {};
  const url = new URL(href(view),location.href).href;
  try {
    await navigator.clipboard.writeText(url);
    clearTimeout(feedback);
    $('#toast').textContent = 'Link copied';
    feedback = setTimeout(()=>$('#toast').textContent='',2100);
  } catch { window.prompt('Copy this link',url); }
};
async function init() {
  const response = await fetch(new URL('./data.json',import.meta.url));
  if (!response.ok) throw new Error('Measurements unavailable: '+response.status);
  data = await response.json();
  render();
  document.addEventListener('click',onClick);
  phone.addEventListener('change',()=>{ if ($('#plot')) draw(); });
  main.addEventListener('change',onChange);
  main.addEventListener('input',e=>{
    if (e.target.id==='scrub') { stop(); tick=+e.target.value; draw(); }
    else if (state.page==='decisions') filter();
  });
  main.addEventListener('keydown',e=>{
    if (e.target.dataset.part && ['Enter',' '].includes(e.key)) { e.preventDefault(); component(e.target.dataset.part); }
  });
  document.addEventListener('visibilitychange',()=>{ if (document.hidden) stop(); });
  window.addEventListener('hashchange',()=>{ render(); window.scrollTo(0,0); });
}
init().catch(err=>{
  main.innerHTML = '<p class="loading">The measurements could not be loaded. Reload the page or open the static map below.</p>';
  console.error(err);
});
