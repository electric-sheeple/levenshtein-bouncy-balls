import {choices} from './choices.js';
import {partName} from './diagram.js';
import {setting} from './switches.js';
import {createSky,colors} from './sky.js';

const byId=Object.fromEntries(choices.map(c=>[c.id,c]));
const counterpart={ryzen:'ada',i9:'titan',gb10:'gb10-gpu',ada:'ryzen-16',titan:'i9-16','gb10-gpu':'gb10-20'};
const title=t=>t.label+(t.gpu?'':' · '+t.count+'T');
const upper=r=>r.toUpperCase();
const fmt=n=>n.toFixed(2);
const option=(id,label,selected)=>`<option value="${id}"${selected?' selected':''}>${label}</option>`;
const focusPaths={
  a1:['P2','J2','L1','U6','R2'], b:['P1','J3','L3','U4','R1'], a2:['P3','J5','L4','U2','R1'],
  c:['P2','J5','L6','U7','R1'], mp:['P3','J1','L1','U3','R2'],
};
// The cutaway also shows the host in front of the GPU. C resolves shortcuts
// before dispatch and partitions its descriptor list by warp capacity.
const gpuParts={
  c:{P1:['host'],P2:['host'],J7:['host','scheduler','cores'],L7:['host','cores','lanes','cache'],
    U3:['lanes','registers','memory'],R2:['host','memory','cores']},
  a2:{P1:['host','lanes','memory'],R2:['host','memory','cores']},
};
const glyphs={
  home:'<circle cx="12" cy="12" r="7"/><path d="M12 2v5m0 10v5M2 12h5m10 0h5"/>',
  plus:'<path d="M12 5v14M5 12h14"/>',minus:'<path d="M5 12h14"/>',
  expand:'<path d="M9 4H4v5m11-5h5v5M9 20H4v-5m11 5h5v-5"/>',
  orbit:'<ellipse cx="12" cy="12" rx="11" ry="5" transform="rotate(-32 12 12)"/><circle cx="12" cy="12" r="3" fill="currentColor"/><circle cx="6" cy="6" r="1"/>'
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

function skyProblem() {
  // One optimal alignment: two substitutions and a final insertion.
  return `<button class="problem" data-command="problem" aria-label="Example: kitten to sitting, three edits. Show alignment.">
    <span class="alignment">${[...'kitten·'].map((a,i)=>`<span class="${a!=='sitting'[i]?'edit':''}">${a}<i></i>${'sitting'[i]}</span>`).join('')}</span>
    <span class="distance"><b>3</b> edits</span></button>`;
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
      <div class="sky" role="group" aria-label="3D decision tangle and hardware. Select a sphere or a chip area.">
        <canvas aria-hidden="true"></canvas>
        ${skyProblem()}
        <div class="camera">
          ${cameraButton('plus','Zoom in')}${cameraButton('minus','Zoom out')}${cameraButton('home','Reset view')}
          <button data-command="motion"></button>${cameraButton('expand','Toggle wide view')}
        </div>
        <div class="flight-guide"><span>Drag to orbit · Scroll to zoom</span><span>Tap a decision or chip</span></div>
        <div class="flight-tip" hidden></div>
        <div class="flight-callout" aria-live="polite" hidden></div>
      </div>
      <div class="flight-track">
        <button data-command="tour"></button>
        <button data-command="inspect"></button>
        <div class="waypoints">${Object.entries(stages).map(([k,name])=>`<button data-waypoint="${k}" style="--tone:${colors[k]}"><i></i>${name}</button>`).join('')}</div>
      </div>
    </div><aside class="inspector" aria-label="Decision and measured choices"></aside></div>
    </section>`;
  let state,paths,path,sky,changed=new Set(),nodes,hover,selectedPart,anchor,lab,index,notice,previous;
  let tourTimer, tourAt=-1, motion=!matchMedia('(prefers-reduced-motion: reduce)').matches;
  const abort=new AbortController();
  const listen=(el,event,handler)=>el.addEventListener(event,handler,{signal:abort.signal});
  const get=id=>forRoute(byId[id],path.route,path.target.gpu);
  const needed=id=>(path.target.gpu && gpuParts[path.route]?.[id]) || get(id).parts;
  const entry=id=>selectPath(paths,path,id);
  const reveal=()=>{
    if(matchMedia('(max-width:940px)').matches) $('.flight-view').scrollIntoView({block:'nearest'});
  };
  const jump=(p,id,replace=false)=>navigate({target:p.target.id,route:p.route,choice:id},replace);
  const currentLabel=p=>upper(p.route)+(p.target===path.target?'':p.target.gpu?' · GPU':' · CPU');
  const lead=k=> {
    const preferred=focusPaths[path.route]['PJLUR'.indexOf(k)];
    return path.values[preferred]?preferred:findChoice(k,path.route,path.target);
  };
  function motionLabel() {
    const b=$('[data-command=motion]');
    b.title=motion?'Pause flow':'Animate flow';
    b.setAttribute('aria-label',b.title); b.innerHTML=icon(motion?'pause':'play');
  }
  function tourLabel() {
    const b=$('[data-command=tour]');
    b.innerHTML=tourAt<0?icon('play')+'Fly route':icon('pause')+'End flight';
    b.setAttribute('aria-pressed',String(tourAt>=0));
  }
  function interrupt() {
    clearTimeout(tourTimer);tourAt=-1;tourLabel();
    $('.flight-callout').hidden=true;
  }
  function callout(label,text) {
    const box=$('.flight-callout');
    box.hidden=false;
    box.innerHTML=`<b>${label}</b><span>${text}</span>`;
  }
  function fly() {
    if(tourAt>=6) {interrupt();sky.reset();return}
    if(tourAt===5) {
      jump(path,'R2',true);
      sky.focus('memory',true);
      callout('Back to memory','2,556 distances · original pair order');
    } else {
      const id=lead('PJLUR'[tourAt]);
      jump(path,id,tourAt>0);sky.focus(id,true);
      callout((tourAt+1)+' / 5 · '+get(id).title,path.values[id]+' → '+needed(id).map(k=>partName(k,path.target.gpu)).join(' · '));
    }
    tourTimer=setTimeout(()=>{tourAt++;fly()},5200);
  }
  function highlight() {
    const id=hover && path.values[hover]?hover:state.choice;
    const hardware=new Set(selectedPart?[selectedPart]:needed(id));
    const clients=selectedPart?Object.keys(path.values).filter(k=>needed(k).includes(selectedPart)):[];
    const pending=new Set(hover && !path.values[hover]?diff(path,entry(hover)):[]);
    const overrides={};
    if(index>=0 && lab) {
      if(lab.type==='chain') {
        overrides.L1=index>=1?'Packed':'One / lane';
        overrides.L2=index>=2?'Two texts':'One text';
        overrides.L3=index>=3?'Pair + reorder':'Unpaired';
      } else if(lab.type==='grid') {
        overrides.L5=index>=2?'Two scans':'One scan';
        overrides.U5=index%2?'Delay':'Lookup';
      } else overrides[state.choice]=lab.names[index];
    }
    sky.update({target:path.target,active:new Set(Object.keys(path.values)),selected:state.choice,overrides,
      preview:id!==state.choice?id:null,parts:hardware,hover:selectedPart,clients,pending,changed,names:nodes});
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
    for(const el of main.querySelectorAll('[data-waypoint]')) el.setAttribute('aria-pressed',String(state.choice[0]===el.dataset.waypoint));
    for(const key of ['target','input','mode']) $('#f-'+key).value=state[key];
    $('[data-command=inspect]').textContent=state.choice+' · '+get(state.choice).title+' ↓';
    tourLabel();motionLabel();
  }

  function details() {
    const id=state.choice, c=get(id), t=path.target;
    const time=p=>data.runs[state.mode][p.target.id][state.input][p.route];
    const variants=Object.keys(routes).map(r=>paths.find(p=>p.route===r && p.values[id])).filter(Boolean);
    const adopted=selectedPart && partName(selectedPart,t.gpu);
    const uses=selectedPart?choices.filter(item=>path.values[item.id] && needed(item.id).includes(selectedPart)):[];
    const message=notice?`<div class="rewire"><div class="f-line"><span role="status">${notice}</span>
      <button data-command="undo">Undo</button></div>
      ${changed.size?`<details><summary>${changed.size} decisions changed</summary>${[...changed].map(k=>
        `<div><b>${k} · ${byId[k].title}</b><br>${previous.values[k]||'—'} → ${path.values[k]||'—'}</div>`).join('')}</details>`:''}</div>`:'';
    const panel=$('.inspector');
    panel.style.setProperty('--tone',colors[id[0]]);
    panel.innerHTML=`<div class="readout"><div><span class="f-micro">Route ${upper(path.route)}</span><b>${routes[path.route]}</b></div>
      <div><a href="${source(data.sources[state.mode])}" title="Open the matched run medians">Whole list ↗</a><strong>${fmt(time(path))} <small>µs</small></strong></div></div>
      ${state.mode==='repeat' && path.route==='mp'?`<p class="reuse">Same list: reuses the plan${t.gpu?' and saved shortcut results':''}.</p>`:''}
      ${message}
      <section class="what"><div class="f-line"><label class="f-micro" for="f-decision">${stages[id[0]]} / ${id}</label>
        <select id="f-decision" aria-label="All decisions">${choices.map(({id:k,title})=>option(k,k+' · '+title+(path.values[k]?'':' ↻ '+currentLabel(entry(k))),k===id)).join('')}</select></div>
        <h2>${c.title}</h2><p>${c.question}</p>
        <details><summary>How it works</summary><p>${c.explanation}</p></details>
        <div class="f-actions"><button data-command="focus">${svg('expand')} Focus</button>
        <a href="${href({page:'explorer',layout:'',step:'',probe:''})}">Open in Explorer ↗</a></div>
      </section>
      <section class="settings"><div class="f-line"><h3>Implementation</h3><span>µs / list</span></div>
        ${variants.map(p=>`<button data-implement="${p.route}" class="${p===path?'chosen':''}" aria-pressed="${p===path}"
            title="${p===path?'Current route':'Reconfigure '+diff(path,p).length+' decisions · '+title(p.target)}">
          <b>${currentLabel(p)}</b><span>${p.values[id]}</span><strong>${fmt(time(p))}</strong></button>`).join('')}
        <p class="f-note">Hollow nodes switch routes. Each switch loads a complete measured configuration.</p>
        ${lab?'<button class="try-lab" data-command="experiment">Try measured switches ↓</button>':''}
      </section>
      <section class="f-hardware"><h3>${icon('cpu')} ${adopted||'On the chip'}</h3>
        ${adopted?`<p>${uses.length?'Select a decision that uses this component.':'No mapped decisions on this route use this component.'}</p>
          <div class="hardware-links">${uses.map(c=>`<button data-jump="${c.id}">${c.id} · ${c.title}</button>`).join('')}
          <button data-command="exitPart">Back to ${id}</button></div>`:
        `<div class="hardware-links">${needed(id).map(k=>`<button data-resource="${k}">${partName(k,t.gpu)}</button>`).join('')}</div><p>${c.hardware}</p>`}
      </section>
      ${labPanel(lab,source,index)}
      <details class="f-about"><summary>Reading the flight</summary>
      <p>Light follows possible data paths, not a call trace. The bright tubes point to resources involved in this decision, not measured utilization. The cutaway is not to scale.</p>
      <p>The word alignment is a teaching example. Times cover 2,556 pairs on the selected input. <a href="${href({page:'method'})}">Measurement method ↗</a></p></details>`;
  }
  function update(s) {
    const old=path, focus=document.activeElement;
    state=s;
    $('.flight-callout').hidden=true;
    paths=pathsFor(targets[s.target],api);
    path=paths.find(p=>p.route===s.route);
    changed=new Set();hover=selectedPart=null;$('.flight-tip').hidden=true;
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
    routeBar();details();highlight();
    if(focus && !focus.isConnected) {
      const {implement,path:buttonRoute}=focus.dataset;
      const selector=buttonRoute?'[data-path="'+buttonRoute+'"]':implement?'[data-implement="'+implement+'"]':'#f-decision';
      $(selector)?.focus({preventScroll:true});
    }
    $('.inspector').scrollTop=0;
    if(s.trial!=='' && lab && +s.trial<lab.samples.length) vary(+s.trial);
  }
  function lookAt(part) {
    selectedPart=part;details();highlight();sky.focus(part);
    if(document.activeElement===document.body) $('[data-command=exitPart]').focus({preventScroll:true});
    if($('.inspector').clientHeight<$('.inspector').scrollHeight) $('.f-hardware').scrollIntoView({block:'nearest'});
    else reveal();
  }
  function choose(id) {
    if(!path.values[id] || selectedPart) sky.reset();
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
    const text=$('.lab p');
    text.innerHTML=index<0?lab.note+' Not part of the route time.':
      `<strong>${lab.names[index]} · ${fmt(lab.samples[index])} µs</strong> ${lab.note} Not part of the route time.`;
  }
  function command(action) {
    if(action==='tour') {
      if(tourAt>=0){interrupt();sky.reset()} else {tourAt=0;fly()}
      return;
    }
    if(action==='motion'){motion=!motion;sky.motion(motion);motionLabel();return}
    interrupt();
    if(action==='home' || action==='exitPart') {
      selectedPart=null;sky.reset();details();highlight();
    }
    if(action==='focus') {
      if(selectedPart) {selectedPart=null;details();highlight()}
      sky.focus(state.choice);reveal();
    }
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
    if(action==='undo' && previous) {sky.reset();jump(previous.path,previous.choice)}
    if(action==='problem') {
      const tip=$('.flight-tip');
      tip.innerHTML='<strong>kitten → sitting</strong><span>Replace k with s and e with i. Append g. Three edits.</span>';
      tip.hidden=!tip.hidden;
    }
  }
  sky=createSky($('.sky'),{interrupt});
  listen(main,'click',e=>{
    const button=e.target.closest('button');
    if(!button) return;
    const d=button.dataset;
    if(d.command){command(d.command);return}
    interrupt();
    if(d.node || d.jump) choose(d.node || d.jump);
    if(d.chip || d.resource) lookAt(d.chip || d.resource);
    if(d.waypoint) {const id=lead(d.waypoint);jump(path,id);sky.focus(id)}
    if(d.path) {
      const p=paths.find(p=>p.route===d.path);
      sky.reset();jump(p,findChoice(state.choice,p.route,p.target));
    }
    if(d.implement) {
      const p=paths.find(p=>p.route===d.implement && p.values[state.choice]);
      sky.reset();jump(p,state.choice);reveal();
    }
    if(d.lab) {
      vary(+d.lab);
      state.trial=index<0?'':String(index);
      history.replaceState(null,'',href({trial:state.trial}));
    }
  });
  listen(main,'change',e=>{
    if(!e.target.id.startsWith('f-')) return;
    interrupt();sky.reset();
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
    const id=e.target.closest('[data-node]')?.dataset.node;
    if(e.pointerType==='mouse' && id && id!==hover && tourAt<0) hint(id);
  });
  listen(main,'pointerout',e=>{
    const node=e.target.closest('[data-node]');
    if(node && !node.contains(e.relatedTarget) && hover) hint(null);
  });
  listen(document,'keydown',e=>{
    if(e.key==='Escape') {
      command('home');
      if($('.flight').classList.contains('wide')) command('expand');
    }
  });
  listen(window,'popstate',()=>{interrupt();sky.reset()});
  return {update,destroy(){interrupt();abort.abort();sky.destroy()}};
}
