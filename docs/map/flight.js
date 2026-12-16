import {traffic, exampleLinks, flowPanel, flowChip, linkTip} from './traffic.js';
import {examples, lesson, wordStrip, letterPanel, traceBody} from './letters.js';
import {chipPanel, chipSummary} from './chips.js';
import {choices} from './choices.js';
import {partName,parts} from './diagram.js';
import {setting} from './switches.js';
import {createSky,colors} from './sky.js';

const byId=Object.fromEntries(choices.map(c=>[c.id,c]));
const counterpart={ryzen:'ada',i9:'titan',gb10:'gb10-gpu',ada:'ryzen-16',titan:'i9-16','gb10-gpu':'gb10-20'};
const title=t=>t.label+(t.gpu?'':' · '+t.count+'T');
const upper=r=>r.toUpperCase();
const fmt=n=>n.toFixed(2);
const option=(id,label,selected)=>`<option value="${id}"${selected?' selected':''}>${label}</option>`;
const glyphs={
  planes:'<path d="m2 7 10-5 10 5-10 5zM2 12l10 5 10-5M2 17l10 5 10-5"/>',
  pan:'<path d="M12 2v20M2 12h20M8 6l4-4 4 4M8 18l4 4 4-4M6 8l-4 4 4 4m12-8 4 4-4 4"/>',
  home:'<circle cx="12" cy="12" r="7"/><path d="M12 2v5m0 10v5M2 12h5m10 0h5"/>',
  plus:'<path d="M12 5v14M5 12h14"/>',minus:'<path d="M5 12h14"/>',
  expand:'<path d="M9 4H4v5m11-5h5v5M9 20H4v-5m11 5h5v-5"/>',
  orbit:'<ellipse cx="12" cy="12" rx="11" ry="5" transform="rotate(-32 12 12)"/><circle cx="12" cy="12" r="3" fill="currentColor"/><circle cx="6" cy="6" r="1"/>'
};
const levelQuestion={
  P:'Can we skip the scan? If not, which word supplies the rows?',
  J:'How are comparisons grouped and assigned to workers?',
  L:'Which pairs or parts of a pair run side by side?',
  U:'What does each lane store and how does it update it?',
  R:'How do we recover each distance and put it back in input order?'
};
const svg=id=>`<svg width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${glyphs[id]}</svg>`;

// Only states backed by an actual implementation may become a route.
// A disabled sibling can change its parents, even the backend. Prefer the
// current hardware, then the path with the fewest changed decisions.
export function pathsFor(target,{targets,routes,applicable}) {
  const paths=[];
  for(const t of [target,targets[counterpart[target.device]]]) {
    for(const route of Object.keys(routes)) {
      const values={};
      for(const c of choices) if(applicable(c,route,t.gpu)) values[c.id]=setting(c.id,route,t.gpu,t);
      if(Object.keys(values).length) paths.push({route,target:t,values});
    }
  }
  return paths;
}
const diff=(a,b)=>choices.filter(c=>a.values[c.id]!==b.values[c.id]).map(c=>c.id);
const selectPath=(paths,now,id)=>paths.filter(path=>path.values[id])
  .sort((a,b)=>Number(a.target!==now.target)-Number(b.target!==now.target)||diff(now,a).length-diff(now,b).length)[0];

// The older sweeps are deliberately separate from the matched route time.
// Never add a probe delta to a whole route or construct an unmeasured mix.
function experiment(data,state) {
  const {choice,route,target,input}=state;
  const rows=id=>(data.probes[id]||[]).filter(p=>p.target===target && p.route===route);
  if(route==='b' && ['L1','L2','L3'].includes(choice) && rows('L3').length) {
    const chain=['L1','L2','L3'].map(id=>rows(id)[0]);
    const samples=[chain[0][input][0],...chain.map(p=>p[input][1])];
    return {type:'chain',source:chain[0].source, names:['One per lane','Pack short patterns','Interleave two texts','Pair long scans + reorder'],
      samples, note:'Each step includes the ones above it. The last changes both pairing and tile order.'};
  }
  if(route==='a2' && ['U5','L5'].includes(choice)) {
    const native=rows('U5').filter(p=>p.build==='native');
    if(native.length===2) {
      const samples=[1,2].flatMap(n=>native.find(p=>p.variants[0]==='lookup'+n+'_us')[input]);
      return {type:'grid',source:native[0].source,samples,names:['1 scan · lookup','1 scan · delay','2 scans · lookup','2 scans · delay'],
        note:'Two independent switches: overlap eligible scans and delay masks instead of looking them up per lane.'};
    }
  }
  const tests=rows(choice);
  const probe=tests[0];
  if(!probe) return null;
  if(route==='c' && tests.length>1) {
    // Each C comparison in a sweep uses the exact same baseline row.
    return {type:'pair',source:probe.source,
      names:[...tests.map(p=>p.before),setting(choice,route,target==='ada')],
      samples:[...tests.map(p=>p[input][0]),probe[input][1]],
      note:choice==='L7'?'The block-only variant also changes tile shape. The cutoff compares two mixed policies.':'Each alternative is a separate build, not a combination of switches.'};
  }
  return {type:'pair',source:probe.source,source2:probe.source2,names:[probe.before,probe.after],samples:probe[input],
    note:probe.note || (probe.kind==='bundle'?'Several choices change together.':'A comparison within one earlier experiment.')};
}

function labPanel(lab,source,index) {
  if(!lab) return '';
  const best=Math.min(...lab.samples);
  return `<section class="lab"><div class="f-line"><h3>Earlier experiment</h3>
    <a href="${source(lab.source)}">TSV ↗</a>${lab.source2?`<a href="${source(lab.source2)}">TSV 2 ↗</a>`:''}</div>
    <div class="lab-options ${lab.type}">${lab.names.map((name,i)=>`<button data-lab="${i}" aria-pressed="${index===i}">
      <i></i><span>${name}</span><b class="${lab.samples[i]===best?'quick':''}">${fmt(lab.samples[i])} µs</b></button>`).join('')}</div>
    <p>${lab.note} Not part of the route time.</p></section>`;
}

export function createFlight(main,api) {
  const {targets,stages,routes,forRoute,data,source,href,navigate,findChoice,icon}=api;
  const $=sel=>main.querySelector(sel);
  const cameraButton=(action,name)=>`<button data-command="${action}" title="${name}" aria-label="${name}">${svg(action)}</button>`;
  main.innerHTML=`<section class="flight">
    <header class="f-top"><h1>${svg('orbit')} Algorithm flight</h1>
      <div class="f-routes" role="group" aria-label="Route"></div>
      <div class="f-controls">
        <select id="f-target" aria-label="Processor and workers">${[false,true].map(gpu=>`<optgroup label="${gpu?'GPU':'CPU · workers'}">
          ${Object.values(targets).filter(t=>t.gpu===gpu).map(t=>option(t.id,title(t))).join('')}</optgroup>`).join('')}</select>
        <select id="f-input" aria-label="Input"><option value="words">Words</option><option value="letters">Random letters</option></select>
        <select id="f-mode" aria-label="Warm-up" title="Warm up with reversed or identical words; the timed list stays the same"><option value="changed">Changed list</option><option value="repeat">Same list</option></select>
      </div>
    </header>
    <div class="cockpit"><div class="flight-view">
      <div class="flight-tools">
        <div class="camera">
          ${cameraButton('plus','Zoom in')}${cameraButton('minus','Zoom out')}${cameraButton('pan','Pan instead of orbit (or Shift + drag / Shift + arrows)')}
          ${cameraButton('home','Fit whole scene')}
          <button data-command="motion"></button>${cameraButton('expand','Toggle wide view')}
        </div>
        <div class="view-switch" role="group" aria-label="Decision layout">
          <button data-view="planes" title="Arrange decisions on five parallel planes">${svg('planes')} Planes</button>
          <button data-view="tangle" title="Show the organic decision tangle">${svg('orbit')} Tangle</button>
        </div>
      </div>
      <div class="sky" role="group" tabindex="0" aria-label="3D decisions and hardware. Select a level, a sphere, a link or a chip area. Left and Right step through the trace. Shift and arrows pan.">
        <canvas aria-hidden="true"></canvas>
        <button class="problem" data-command="problem"></button>
        ${Object.entries(stages).map(([k,name],i)=>`<button data-level="${k}" class="plane-label" style="--tone:${colors[k]}"
          title="Inspect ${name} decisions" aria-label="Inspect ${name} decisions"><span>0${i+1}</span> ${name}</button>`).join('')}
        <div class="flight-guide"><span>← → Step · Drag to orbit · Shift to pan · Click a line to inspect</span><span>Tap a decision, line or chip</span></div>
        <div class="flight-callout" aria-live="polite" hidden></div>
      </div>
      <div class="flight-cue"></div>
      <div class="flight-tip" hidden></div>
      <div class="flight-track">
        <button data-command="tour"></button>
        <button data-command="follow" title="Follow the current stage with the camera">${svg('orbit')} Follow</button>
        <button data-command="inspect"></button>
        <div class="waypoints">${Object.entries(stages).map(([k,name])=>`<button data-waypoint="${k}" style="--tone:${colors[k]}"><i></i>${name}</button>`).join('')}</div>
      </div>
    </div><aside class="inspector" aria-label="Flight inspector"></aside></div>
    </section>`;
  let state,paths,path,sky,links,selectedLink,sample,changed=new Set(),nodes,hover,selectedPart,anchor,lab,index,notice,previous;
  let pane='decision', level, pinned=false, example=0, trace, step=0, cell=null;
  let timer, tracing=false, playing=false, pan=false, motion=!matchMedia('(prefers-reduced-motion: reduce)').matches;
  let following=motion;
  const abort=new AbortController();
  const listen=(el,event,handler)=>el.addEventListener(event,handler,{signal:abort.signal});
  const get=id=>forRoute(byId[id],path.route,path.target.gpu);
  const needed=id=>links.hardware[id].map(e=>e.part);
  const clientsOf=part=>Object.values(links.hardware).flat().filter(e=>e.part===part);
  function connections(id) {
    return beat() || sample ? exampleLinks(links,path,id,state.mode) : links.hardware[id];
  }
  const entry=id=>selectPath(paths,path,id);
  const reveal=()=>{
    if(matchMedia('(max-width:940px)').matches) $('.flight-view').scrollIntoView({block:'nearest'});
  };
  const jump=(p,id)=>navigate({target:p.target.id,route:p.route,choice:id});
  const currentLabel=p=>upper(p.route)+(p.target===path.target?'':p.target.gpu?' · GPU':' · CPU');
  function motionLabel() {
    const b=$('[data-command=motion]');
    b.title=motion?'Freeze background particles':'Animate background particles';
    b.setAttribute('aria-label',b.title); b.innerHTML=icon(motion?'pause':'play');
  }
  // The trace, camera and pinned selection have separate lifetimes. Running
  // a step never navigates, changes the benchmark or replaces a user's panel.
  function follow(on) {
    following=on;
    $('[data-command=follow]').setAttribute('aria-pressed',String(on));
    if(on) sky.follow(trace.frames[step].id);
    else sky.hold();
  }
  function beat() {
    return tracing || pane==='letters' ? trace.frames[step] : null;
  }
  function traceView() {
    const f=trace.frames[step], current=beat();
    const b=$('[data-command=tour]');
    b.innerHTML=playing?icon('pause')+'Pause':icon('play')+(step?'Resume':'Fly route');
    b.setAttribute('aria-pressed',String(playing));
    $('[data-command=follow]').setAttribute('aria-pressed',String(following));
    const problem=$('.problem');
    problem.setAttribute('aria-label',trace.from+' to '+trace.to+', '+trace.total+' edits. Trace the letters.');
    problem.innerHTML=wordStrip(trace,current || trace.frames[0]);
    const cue=$('.flight-cue');
    cue.style.setProperty('--tone',current?colors[f.id[0]]:'var(--cyan)');
    const shown=current?connections(f.id):selectedPart?clientsOf(selectedPart):level?[]:connections(state.choice);
    const caption=current?
      `<button data-command="problem"><b>${f.id} · ${f.title}</b><span>${f.text}</span></button>`:
      `<button data-panel="chip">${icon('cpu')}<b>${path.target.name}</b><span>${chipSummary(path.target)} ↗</span></button>`;
    cue.innerHTML='<div class="cue-caption">'+caption+'</div>'+
      (shown.length?'<div class="flow-strip" aria-label="Hardware links">'+shown.slice(0,3).map(flowChip).join('')+'</div>':'');
    for(const el of main.querySelectorAll('[data-waypoint]')) {
      el.setAttribute('aria-pressed',String((current?.id[0]||level||state.choice[0])===el.dataset.waypoint));
    }
    if(pane==='letters') {
      const play=$('[data-command=playTrace]');
      play.innerHTML=icon(playing?'pause':'play');
      play.setAttribute('aria-label',playing?'Pause trace':'Play trace');
      $('.letter-body').innerHTML=traceBody(trace,f,cell);
      $('#letter-step').value=step;
      $('#letter-step').setAttribute('aria-valuetext',f.title);
      $('[data-command=prev]').disabled=!step;
      $('[data-command=next]').disabled=step===trace.frames.length-1;
    }
    highlight();
  }
  function advance() {
    tracing=true; clearTimeout(timer);
    const f=trace.frames[step];
    traceView();
    if(following) sky.follow(f.id);
    if(playing) timer=setTimeout(()=>{
      step=(step+1)%trace.frames.length;
      advance();
    },f.duration);
  }
  function seek(to,inspect=null) {
    step=to; cell=inspect; playing=false;
    advance();
  }
  function callout(label,text) {
    const box=$('.flight-callout');
    box.hidden=false;
    box.innerHTML=`<b>${label}</b><span>${text}</span>`;
  }
  function highlight() {
    const current=beat();
    const id=current?.id || (hover && path.values[hover]?hover:state.choice);
    const group=level && !current && !path.values[hover];
    const flows=current?connections(id):selectedPart?clientsOf(selectedPart):group?[]:connections(id);
    const hardware=new Set(group?Object.keys(path.values).filter(k=>k[0]===level).flatMap(needed):
      selectedPart && !current?[]:flows.map(e=>e.part));
    if(selectedPart) hardware.add(selectedPart);
    const clients=selectedPart && !current?flows.map(e=>e.id):[];
    const pending=new Set(hover && !path.values[hover]?diff(path,entry(hover)):[]);
    const overrides={};
    if(index>=0 && lab && !level) {
      if(lab.type==='chain') {
        overrides.L1=index>=1?'Packed':'One / lane';
        overrides.L2=index>=2?'Two texts':'One text';
        overrides.L3=index>=3?'Pair + reorder':'Unpaired';
      } else if(lab.type==='grid') {
        overrides.L5=index>=2?'Two scans':'One scan';
        overrides.U5=index%2?'Delay':'Lookup';
      } else overrides[state.choice]=lab.names[index];
    }
    const feed=links.edges.some(e=>e.from==='U5' && e.to==='U1')?'U5':'U3';
    sky.update({edges:links.edges,flows,feed,numeric:trace.numeric,selectedLink:current?null:selectedLink,target:path.target,active:new Set(Object.keys(path.values)),selected:state.choice,overrides,
      preview:id,parts:hardware,hover:selectedPart,clients,pending,changed,names:nodes,
      beat:current, playing, level, group, total:trace.total, pinned:pane==='decision' && !level});
  }
  function hint(id) {
    const tip=$('.flight-tip');
    tip.hidden=!id;
    hover=id;
    if(id) {
      const p=entry(id);
      tip.innerHTML=`<strong>${id} · ${byId[id].title}</strong><span>${p.values[id]}</span>
        ${p===path?'':'<span>↻ '+currentLabel(p)+' · '+diff(path,p).length+' decisions change</span>'}`;
    }
    highlight();
  }
  function routeBar() {
    $('.f-routes').innerHTML=Object.entries(routes).map(([r,n])=>{
      const dest=paths.find(p=>p.route===r);
      return `<button data-path="${r}" aria-label="${upper(r)} · ${n}${dest.target!==path.target?' · switch to CPU':''}"
        title="${n}${dest.target!==path.target?' · switch to CPU':''}" aria-pressed="${r===state.route}"
        class="${dest.target!==path.target?'reroute':''}">${upper(r)}</button>`;
    }).join('');
    for(const key of ['target','input','mode']) $('#f-'+key).value=state[key];
    motionLabel();
  }

  function levelPanel(k) {
    const row=choices.filter(c=>c.id[0]===k);
    const active=row.filter(c=>path.values[c.id]);
    const item=({id,title})=>{
      const on=path.values[id];
      return `<button data-jump="${id}" class="${on?'':'other-route'}"><b>${id}</b>
        <span>${title}<small>${on||'↻ Switch to '+currentLabel(entry(id))}</small></span><i>›</i></button>`;
    };
    return `<section class="level-panel">
      <span class="f-micro">Level 0${Object.keys(stages).indexOf(k)+1} / 05</span>
      <h2>${stages[k]}</h2><p>${levelQuestion[k]}</p>
      <h3>On route ${upper(path.route)} · ${active.length} of ${row.length}</h3>
      ${active.map(item).join('')}
      ${active.length===row.length?'':'<h3>Other routes</h3>'+row.filter(c=>!path.values[c.id]).map(item).join('')}
      <p class="f-note">Levels group related decisions, not synchronized steps. Follow the green line along the edge to see how a shortcut can skip the scan.</p>
    </section>`;
  }
  function details() {
    const id=state.choice, c=get(id), t=path.target;
    const time=p=>data.runs[state.mode][p.target.id][state.input][p.route];
    const variants=Object.keys(routes).map(r=>paths.find(p=>p.route===r && p.values[id])).filter(Boolean);
    const label=pane==='flow'?id+' links':level?stages[level]+' decisions':selectedPart?partName(selectedPart,t.gpu):pane==='letters'?'Trace letters':id+' · '+c.title;
    $('[data-command=inspect]').textContent=label+' ↓';
    const uses=selectedPart?clientsOf(selectedPart).map(e=>({...byId[e.id],flow:e})):[];
    const message=notice?`<div class="rewire"><div class="f-line"><span role="status">${notice}</span>
      <button data-command="undo">Undo</button></div>
      ${changed.size?`<details><summary>${changed.size} decisions changed</summary>${[...changed].map(k=>
        `<div><b>${k} · ${byId[k].title}</b><br>${previous.values[k]||'—'} → ${path.values[k]||'—'}</div>`).join('')}</details>`:''}</div>`:'';
    const panel=$('.inspector');
    panel.style.setProperty('--tone',pane==='decision'?colors[level||id[0]]:'var(--cyan)');
    const header=`<div class="readout"><div><span class="f-micro">Route ${upper(path.route)}</span><b>${routes[path.route]}</b></div>
      <div><a href="${source(data.sources[state.mode])}" title="Open the matched run medians">Whole list ↗</a><strong>${fmt(time(path))} <small>µs</small></strong></div></div>
      ${state.mode==='repeat' && path.route==='mp'?`<p class="reuse">Same list: reuses the plan${t.gpu?' and saved shortcut results':''}.</p>`:''}
      <div class="panel-tabs" role="group" aria-label="Inspect">${['Decision','Flow','Chip','Letters'].map(name=>
        `<button data-panel="${name.toLowerCase()}" aria-pressed="${pane===name.toLowerCase()}">${name}</button>`).join('')}</div>
      ${message}`;
    panel.scrollTop=0;
    if(level) {panel.innerHTML=header+levelPanel(level);return}
    if(pane==='flow') {
      panel.innerHTML=header+flowPanel(id,selectedLink,links,path,c,connections(id));
      return;
    }
    if(pane!=='decision') {
      panel.innerHTML=header+(pane==='letters'?letterPanel(trace):chipPanel(t,selectedPart,uses));
      return;
    }
    panel.innerHTML=header+`<section class="what"><div class="f-line"><button class="f-micro" data-level="${id[0]}" title="All ${stages[id[0]]} decisions">${stages[id[0]]} / ${id}</button>
        <select id="f-decision" aria-label="All decisions">${choices.map(({id:k,title})=>option(k,k+' · '+title+(path.values[k]?'':' ↻ '+currentLabel(entry(k))),k===id)).join('')}</select></div>
        <h2>${c.title}</h2><p>${c.question}</p>
        <details><summary>How it works</summary><p>${c.explanation}</p></details>
        <div class="f-actions"><button data-command="focus">${svg('expand')} Focus</button>
        <a href="${href({page:'explorer',layout:'',step:'',probe:''})}">Open in Explorer ↗</a></div>
      </section>
      <section class="link-summary"><div class="f-line"><h3>Hardware links</h3><button data-panel="flow">Explain links ↗</button></div>
        ${id==='J7' && path.route==='mp'?'<p class="f-note">Pairing already happened on the host. The GPU uses its position in the grid to find a wave in that plan.</p>':''}
        ${links.hardware[id].map(flowChip).join('')}</section>
      <section class="settings"><div class="f-line"><h3>Implementation</h3><span>µs / list</span></div>
        ${variants.map(p=>`<button data-implement="${p.route}" class="${p===path?'chosen':''}" aria-pressed="${p===path}"
            title="${p===path?'Current route':'Reconfigure '+diff(path,p).length+' decisions · '+title(p.target)}">
          <b>${currentLabel(p)}</b><span>${p.values[id]}</span><strong>${fmt(time(p))}</strong></button>`).join('')}
        <p class="f-note">Hollow nodes switch routes. Each switch loads a complete measured configuration.</p>
        ${lab?'<button class="try-lab" data-command="experiment">Try measured switches ↓</button>':''}
      </section>
      <section class="f-hardware"><h3>${icon('cpu')} On the chip</h3>
        <div class="hardware-links">${needed(id).map(k=>`<button data-resource="${k}">${partName(k,t.gpu)}</button>`).join('')}</div><p>${c.hardware}</p>
      </section>
      ${labPanel(lab,source,index)}
      <details class="f-about"><summary>Reading the flight</summary>
      <p>Light follows possible data paths, not a call trace. Arrows show inputs and outputs. Dashed lines show resource use or a constraint, not a transfer. Select any line for its meaning. The cutaway is not to scale.</p>
      <p>The word alignment is a teaching example. Times cover 2,556 pairs on the selected input. <a href="${href({page:'method'})}">Measurement method ↗</a></p></details>`;
  }
  // Copy a paused example, not a moving clock or a viewport-dependent camera.
  function snapshot() {
    if(pane==='flow') return {flow:selectedLink||'all',sample:sample?'1':'',trial:''};
    if(level) return {level,trial:''};
    if(selectedPart) return {chip:selectedPart,trial:''};
    if(pane==='letters') return {example:trace.from,frame:step,cell:cell?.join(',')||'',trial:''};
    return {};
  }
  function restoreSnapshot() {
    const params=new URLSearchParams(location.hash.split('?')[1]);
    const part=params.get('chip');
    const pair=examples.findIndex(([from])=>from===params.get('example'));
    const key=params.get('flow'), line=links.byKey[key];
    if(key==='all' || (Object.hasOwn(links.byKey,key) && [line.id,line.from,line.to].includes(state.choice))) {
      pin('flow');
      selectedLink=line?.key;
      sample=params.get('sample')==='1';
    } else if(Object.hasOwn(parts,part) && (path.target.gpu || part!=='host')) {
      pin('chip',part);
    } else if(pair!==-1) {
      example=pair;
      trace=lesson(path.route,path.target.gpu,example,state.mode);
      const at=Number(params.get('frame'));
      step=Number.isInteger(at) && trace.frames[at]?at:0;
      const [i,j]=(params.get('cell')||'').split(',').map(Number);
      const f=trace.frames[step];
      cell=f.id==='U1' && j===f.j && Number.isInteger(i) && i>=1 && i<=trace.rows.length?[i,j]:null;
      pin('letters');
    } else if(Object.hasOwn(stages,params.get('level'))) {
      pin('decision',params.get('level'));
    } else return;
    clearTimeout(timer);
    playing=tracing=false;
  }
  function update(s) {
    const old=path, oldMode=state?.mode, focus=document.activeElement;
    state=s;
    setView(s.view);
    $('.flight-callout').hidden=true;
    paths=pathsFor(targets[s.target],api);
    path=paths.find(p=>p.route===s.route);
    changed=new Set(); hover=null; $('.flight-tip').hidden=true;
    if(selectedPart==='host' && !path.target.gpu) selectedPart='cores';
    links=traffic(path,s.mode);
    if(!links.byKey[selectedLink]) selectedLink=null;
    const restart=!old || path.route!==old.route || path.target.gpu!==old.target.gpu;
    if(restart || oldMode!==s.mode && s.route==='mp') {
      sample=false;selectedLink=null;
      trace=lesson(path.route,path.target.gpu,example,state.mode);
      step=0; cell=null;
    }
    if(old && (path.target!==old.target || path.route!==old.route)) {
      changed=new Set(diff(old,path));
      previous={path:old,choice:anchor,values:old.values};
      const route=p=>upper(p.route)+(old.target===path.target?'':' · '+title(p.target));
      notice=route(old)+' → '+route(path);
    } else notice=null;
    anchor=s.choice;index=-1;lab=experiment(data,state);
    nodes={};
    for(const {id,title} of choices) {
      const p=entry(id);
      nodes[id]=id+' · '+title+' · '+(p===path?'':'Switch to '+currentLabel(p)+': ')+p.values[id];
    }
    restoreSnapshot();
    routeBar(); details();
    if(playing && (restart || oldMode!==s.mode)) advance(); else traceView();
    if(focus && !focus.isConnected) {
      const {implement,path:buttonRoute}=focus.dataset;
      const selector=buttonRoute?'[data-path="'+buttonRoute+'"]':implement?'[data-implement="'+implement+'"]':'#f-decision';
      $(selector)?.focus({preventScroll:true});
    }
    if(pane==='decision' && !level && s.trial!=='' && lab && +s.trial<lab.samples.length) vary(+s.trial);
  }
  function pin(name,part) {
    pane=name; pinned=true; tracing=playing;
    level=name==='decision'?part:null;
    selectedLink=null; sample=false;
    $('.flight-callout').hidden=true;
    selectedPart=name==='chip'?part||selectedPart||'cores':null;
    if($('.flight').classList.contains('wide')) command('expand');
  }
  function inspect(name,part) {
    pin(name,part);
    details(); traceView();
    if(document.activeElement===document.body) $('.panel-tabs [aria-pressed=true]').focus({preventScroll:true});
  }
  function inspectFlow(key) {
    const active=pane==='flow' && !key ? state.choice : beat()?.id || state.choice;
    const e=links.byKey[key];
    const id=e?.id || (e && e.to!==active?e.from:active);
    const example=Boolean(beat() || sample);
    const toggle=selectedLink===key && id===state.choice;
    pin('flow');
    sample=example;
    selectedLink=toggle?null:e?.key;
    if(id!==state.choice) jump(path,id);
    else {details();traceView()}
    if(matchMedia('(max-width:940px)').matches) command('inspect');
  }
  function choose(id) {
    pin('decision');
    jump(entry(id),id);
    reveal();
  }
  function vary(i) {
    index=index===i?-1:i;
    const buttons=main.querySelectorAll('[data-lab]');
    buttons.forEach((b,j)=>{
      b.setAttribute('aria-pressed',String(j===index));
      b.classList.toggle('included',lab.type==='chain' && index>j);
    });
    const affected=lab.type==='chain'?['L1','L2','L3']:lab.type==='grid'?['L5','U5']:[state.choice];
    changed=new Set(index<0?[]:affected);highlight();
    if(index>=0) callout('Earlier experiment · '+fmt(lab.samples[index])+' µs',lab.names[index]);
    else $('.flight-callout').hidden=true;
    const text=$('.lab p');
    if(!text) return;
    text.innerHTML=index<0?lab.note+' Not part of the route time.':
      `<strong>${lab.names[index]} · ${fmt(lab.samples[index])} µs</strong> ${lab.note} Not part of the route time.`;
  }
  function command(action) {
    const delta=action==='prev'?-1:action==='next'?1:0;
    if(delta || action==='tour' || action==='playTrace') {
      if(!delta) playing=!playing;
      else {
        // From the overview, show the first frame rather than skipping it.
        // Once inside the trace, step without changing the playback state.
        const next=!beat() && !step ? 0 : step+delta;
        if(!trace.frames[next]) return;
        step=next;
      }
      $('.flight-callout').hidden=true;
      if(!pinned && pane!=='letters') {pane='letters'; details()}
      cell=null; advance(); return;
    }
    if(action==='follow') follow(!following);
    if(action==='pan') {
      pan=!pan;
      $('.sky').classList.toggle('panning',pan);
      $('[data-command=pan]').setAttribute('aria-pressed',String(pan));
    }
    if(action==='motion'){motion=!motion;sky.motion(motion);motionLabel()}
    if(action==='home') {follow(false); sky.reset()}
    if(action==='focus') {follow(false); sky.focus(selectedPart||state.choice); reveal()}
    if(action==='inspect') $('.inspector').scrollIntoView({block:'start'});
    if(action==='experiment') {
      $('.lab').scrollIntoView({block:'nearest'});
      $('.lab button').focus({preventScroll:true});
    }
    if(action==='plus'|| action==='minus') sky.zoom(action==='plus'?1.22:1/1.22);
    if(action==='expand') {
      const wide=$('.flight').classList.toggle('wide');
      $('[data-command=expand]').setAttribute('aria-pressed',String(wide));
    }
    if(action==='undo' && previous) jump(previous.path,previous.choice);
    if(action==='problem') {
      inspect('letters');
      if(matchMedia('(max-width:940px)').matches) command('inspect');
    }
  }
  function setView(view) {
    for(const button of main.querySelectorAll('[data-view]'))
      button.setAttribute('aria-pressed',String(button.dataset.view===(view||'planes')));
    sky.arrange(view!=='tangle');
  }
  sky=createSky($('.sky'),{
    manual:()=>{if(following) follow(false)},
    inspect:part=>inspect('chip',part),
    inspectFlow,
    describe(e) {
      const tip=$('.flight-tip');
      tip.hidden=!e;
      if(e) tip.innerHTML=linkTip(e);
    }
  });
  listen(main,'click',e=>{
    const button=e.target.closest('button');
    if(!button) return;
    const d=button.dataset;
    if(d.command){command(d.command);return}
    if(d.view) {
      state.view=d.view==='tangle'?'tangle':'';
      setView(state.view);
      history.replaceState(null,'',href(snapshot()));
    }
    if(d.level) inspect('decision',d.level);
    if(d.flow || d.panel==='flow') {inspectFlow(d.flow);return}
    if(d.panel) inspect(d.panel);
    if(d.node || d.jump) choose(d.node || d.jump);
    if(d.chip || d.resource) inspect('chip',d.chip || d.resource);
    if(d.waypoint) {
      const to=trace.frames.findIndex(f=>f.id[0]===d.waypoint);
      if(pane==='decision' && !beat()) {
        const id=trace.frames[to].id;
        choose(id);
        if(following) sky.follow(id);
      } else seek(to);
    }
    if(d.cell || d.col) {
      const coords=d.cell?d.cell.split(',').map(Number):null;
      const col=coords?coords[1]:Number(d.col);
      seek(trace.frames.findIndex(f=>f.j===col && !f.compare),coords);
      const target=d.cell?`[data-cell="${d.cell}"]`:`[data-col="${d.col}"]`;
      $(target).focus({preventScroll:true});
    }
    if(d.path) {
      const p=paths.find(p=>p.route===d.path);
      jump(p,findChoice(state.choice,p.route,p.target));
    }
    if(d.implement) {
      const p=paths.find(p=>p.route===d.implement && p.values[state.choice]);
      jump(p,state.choice);reveal();
    }
    if(d.lab) {
      vary(+d.lab);
      state.trial=index<0?'':String(index);
      history.replaceState(null,'',href({trial:state.trial}));
    }
  });
  listen(main,'input',e=>{
    if(e.target.id==='letter-step') seek(Number(e.target.value));
  });
  listen(main,'change',e=>{
    if(e.target.id==='example-pair') {
      example=Number(e.target.value);
      trace=lesson(path.route,path.target.gpu,example,state.mode);
      step=0; cell=null;
      details(); advance();
      $('#example-pair').focus({preventScroll:true});
    }
    if(!e.target.id.startsWith('f-')) return;
    const key=e.target.id.slice(2), value=e.target.value;
    if(key==='decision') {choose(value);return}
    if(key==='target') {
      const t=targets[value];
      const next=pathsFor(t,api).filter(p=>p.target===t);
      const p=next.find(p=>p.route===path.route)||next.find(p=>p.values[state.choice])||next[0];
      jump(p,findChoice(state.choice,p.route,t));
    } else navigate({[key]:value});
  });
  listen(main,'pointerover',e=>{
    if(e.pointerType!=='mouse') return;
    const key=e.target.closest('[data-flow]')?.dataset.flow;
    if(key) sky.emphasize(key);
    const id=e.target.closest('[data-node]')?.dataset.node;
    const row=e.target.closest('.level-panel [data-jump]')?.dataset.jump;
    if(id && id!==hover) hint(id);
    if(row && row!==hover) {hover=row;highlight()}
  });
  listen(main,'pointerout',e=>{
    const link=e.target.closest('[data-flow]');
    if(link && !link.contains(e.relatedTarget)) sky.emphasize(null);
    const node=e.target.closest('[data-node],.level-panel [data-jump]');
    if(node && !node.contains(e.relatedTarget) && hover) hint(null);
  });
  listen(document,'keydown',e=>{
    if(e.key==='ArrowLeft' || e.key==='ArrowRight') {
      if(e.defaultPrevented || e.altKey || e.ctrlKey || e.metaKey || e.shiftKey || e.isComposing) return;
      // Handle our own slider too: native range input would pause the tour.
      if(e.target.isContentEditable || e.target.closest?.('select,textarea,input:not(#letter-step)')) return;
      e.preventDefault();
      command(e.key==='ArrowLeft'?'prev':'next');
    }
    if(e.key==='Escape') {
      command('home');
      if($('.flight').classList.contains('wide')) command('expand');
    }
  });
  return {update,snapshot,destroy(){clearTimeout(timer);abort.abort();sky.destroy()}};
}
