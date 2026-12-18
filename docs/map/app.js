import {machines,targets,modes,examples,shapes,levels,labels,getPath,setCaptures,defaultPair,findPath,sourceSections} from './model.js';
import {diagram,graphFocus,branchPath,pathOptions,alternatives,binding,comparison,cutaway} from './graph.js';
import {traffic,flowChip,ends} from './traffic.js';
import {icon} from './icons.js';
import {createSky,colors} from './sky.js';
import {chipPanel,chipSummary} from './chips.js';
import {parts,partName} from './diagram.js';
import {lesson,strip,framePanel} from './trace.js';
import {recorded} from './record.js';
import {times} from './times.js';

const $=q=>document.querySelector(q);
const main=$('#main'), views={explorer:'Explorer',flight:'Flight',times:'Measurements',source:'Source'};
const motionQuery=matchMedia('(prefers-reduced-motion: reduce)');
let data,source,path,links,trace,sky,disconnect,timer,toastTimer,previous;
let state,playing=false,following=!motionQuery.matches,pan=false,motion=!motionQuery.matches;
const esc=s=>String(s).replaceAll('&','&amp;').replaceAll('<','&lt;').replaceAll('>','&gt;').replaceAll('"','&quot;');
const valid=(map,v,def)=>Object.hasOwn(map,v)?v:def;
const bound=(n,max)=>Math.max(0,Math.min(Number.parseInt(n,10)||0,max));
const current=()=>path.steps.find(s=>s.id===state.id);
const flying=()=>state.view==='flight';
const frame=()=>state.frame===null?null:trace.frames[state.frame];
const readingMask=()=>state.pin?Boolean(links.index[state.flow]?.lookup):Boolean(frame()?.compare);
const signals=s=>links.hardware[s.id].filter(e=>e.lookup===readingMask());
const stepById=id=>path.steps.find(s=>s.id===id);
const cmd=(id,name,art,txt='')=>'<button type="button" data-command="'+id+'" title="'+name+'" aria-label="'+name+'">'+(art?icon(art):'')+txt+'</button>';
const opt=(v,text,chosen)=>'<option value="'+v+'" '+(v===chosen?'selected':'')+'>'+text+'</option>';

function notify(s) {
  $('#toast').textContent=s;
  clearTimeout(toastTimer);
  toastTimer=setTimeout(()=>$('#toast').textContent='',3500);
}
function setPath(p) {
  path=p;
  links=traffic(p);
  trace=lesson(p);
  if(trace.total!==p.record.distance) throw Error('Letter replay differs from recorded output');
}
function read() {
  const [view,query]=location.hash.slice(1).split('?'), q=new URLSearchParams(query);
  if(q.has('route')||q.has('choice')||['decisions','benchmarks','related','method'].includes(view)) {
    location.replace('classic/'+location.hash);
    return;
  }
  setPath(getPath(targets[valid(targets,q.get('target'),'ryzen-1')],valid(examples,q.get('case'),'short'),
    q.has('pair')?Number(q.get('pair')):undefined));
  const id=q.get('step'), part=q.get('chip');
  const value=q.has('frame')?bound(q.get('frame'),trace.frames.length-1):null;
  state={view:valid(views,view,'explorer'),id:stepById(id)?id:trace.frames[value]?.id||'L1',
    frame:value,part:Object.hasOwn(parts,part)&&(path.target.gpu||part!=='host')?part:null,
    level:valid(levels,q.get('level'),null),flow:valid(links.index,q.get('flow'),null),
    log:view==='flight'&&q.get('record')==='1',
    layout:q.get('layout')==='tangle'?'tangle':'planes',list:valid(data.lists,q.get('list'),'standard'),
    input:q.get('input')==='letters'?'letters':'words',pin:q.get('pin')==='1'};
  if(state.flow) state.id=links.index[state.flow].id;
  if(state.part||state.level||state.flow||state.log) state.pin=true;
  if(frame()&&!state.pin) state.id=frame().id;
  state.section=view==='source'?bound(q.get('section'),sourceSections(path,current()).length-1):0;
  previous=null;playing=false;
  render();
}
function href(view=state.view) {
  const q=new URLSearchParams({target:path.target.id,case:path.key,step:state.id});
  if(path.ordinal!==defaultPair(path.key)) q.set('pair',path.ordinal);
  if(view==='flight'&&state.log) q.set('record','1');
  const section=state.view==='source'?state.section:readingMask()?1:0;
  if(view==='source'&&section) q.set('section',section);
  for(const [key,value] of Object.entries({frame:state.frame,chip:state.part,level:state.level,flow:state.flow,
    layout:state.layout==='tangle'?'tangle':null,pin:state.pin?'1':null,
    list:state.list==='standard'?null:state.list,input:state.input==='letters'?'letters':null})) {
    if(value!=null) q.set(key,value);
  }
  return '#'+view+'?'+q;
}
function sync() {
  if(location.hash!==href()) history.replaceState(null,'',href());
  for(const a of document.querySelectorAll('[data-view]')) {
    a.href=href(a.dataset.view);
    if(a.dataset.view===state.view) a.setAttribute('aria-current','page');
    else a.removeAttribute('aria-current');
  }
}
function go(view) {
  if(view===state.view) return;
  if(state.log) clearFocus();
  playing=false;state.section=view==='source'&&readingMask()?1:0;
  history.pushState(null,'',href(view));state.view=view;
  render();window.scrollTo(0,0);
}
function clearFocus() {
  state.level=state.part=state.flow=null;
  state.pin=state.log=false;
}
function change(p,jump=null,keepLog=state.log&&!jump) {
  if(!p) return;
  const before=path, old=state.id;
  if(p!==path) previous={path,id:state.id};
  clearFocus();state.frame=null;
  setPath(p);
  state.id=stepById(jump)?jump:stepById(old)?old:'L1';
  state.log=keepLog;
  state.pin=state.log||playing&&Boolean(jump);
  const altered=p.steps.filter(s=>before.steps.find(b=>b.id===s.id)?.value!==s.value).map(s=>s.id);
  if(flying()) {
    $('.pickers').outerHTML=pickers();
    refresh(new Set(altered));schedule();
  } else render();
  if(p!==before) notify(shapes[p.kind]+' · '+p.target.name+' · '+examples[p.key][0]);
}
function choose(id) {
  if(!stepById(id)) {
    change(findPath(path,q=>q.steps.some(s=>s.id===id)),id);
    return;
  }
  clearFocus();state.id=id;state.section=0;
  if(playing) state.pin=true;else state.frame=null;
  if(state.view==='source') showSource();
  else refresh();
}
function inspect(part) {
  if(!Object.hasOwn(parts,part)||(!path.target.gpu&&part==='host')) return;
  clearFocus();state.part=part;state.pin=true;
  refresh();
}
function flow(key) {
  if(!links.index[key]) return;
  clearFocus();state.flow=key;state.pin=true;state.id=links.index[key].id;refresh();
}
function seek(n) {
  state.frame=bound(n,trace.frames.length-1);
  if(!state.pin) {clearFocus();state.id=frame().id}
  refresh();
  if(sky&&following) sky.follow(frame().id);
  schedule();
}
function schedule() {
  clearTimeout(timer);
  if(playing) timer=setTimeout(()=>seek(((state.frame??-1)+1)%trace.frames.length),frame()?.duration||1000);
}
function step(n) {
  if(state.frame===null || state.pin) clearFocus();
  seek(state.frame===null?0:state.frame+n);
}
function toggle() {
  playing=!playing;
  if(playing && state.frame===null) {clearFocus();seek(0)}
  else {refresh();schedule()}
}
function pickers() {
  const t=path.target, m=machines[t.host];
  const narrow=matchMedia('(max-width: 520px)').matches;
  return '<div class="pickers">'+
    '<label class="picker">'+icon('chip')+'<select aria-label="Machine" id="machine">'+machines.map((a,i)=>
      opt(i,narrow?(t.gpu?['Ada','TITAN RTX','Blackwell']:['Ryzen 9','Core i9','GB10'])[i]:t.gpu?a.gpu:a.name,t.host)).join('')+'</select>'+icon('down')+'</label>'+
    '<div class="switch" role="group" aria-label="Execution mode">'+modes.map((name,i)=>
      '<button data-mode="'+i+'" aria-pressed="'+(i===t.mode)+'">'+icon(['chip','team','gpu'][i])+'<span>'+name+(i===1?' · '+m.cores:'')+'</span></button>').join('')+'</div>'+
    '<label class="picker">'+icon('words')+'<select id="example" aria-label="Example input">'+Object.entries(examples).map(([k,[name,words]])=>
      opt(k,narrow?name:name+' · '+words,path.key)).join('')+'</select>'+icon('down')+'</label>'+
    '<button class="undo" data-command="undo" aria-label="Undo path change" title="Undo path change" '+(!previous?'disabled':'')+'>'+icon('undo')+'</button></div>';
}
function player() {
  return '<div class="player">'+cmd('play','Play trace','play')+cmd('back','Previous substep (←)','prev')+
    '<span class="counter"></span><input type="range" min="0" step="1" id="progress" aria-label="Trace substep">'+
    cmd('forward','Next substep (→)','next')+cmd('restart','Return to path overview','reset')+'</div>';
}
function chamber() {
  const camera=[['plus','Zoom in'],['minus','Zoom out'],['pan','Pan instead of orbit'],['reset','Reset view']];
  return '<div class="flight-view"><div class="tools">'+
    '<div class="camera">'+camera.map(([id,text])=>cmd(id,text,id)).join('')+'</div>'+
    '<div class="switch">'+cmd('planes','Stacked planes','layers','Planes')+cmd('tangle','Organic tangle','branch','Tangle')+'</div>'+
    '<div class="switch">'+cmd('follow','Follow playback with the camera',null,'Follow')+cmd('motion','Animate signals',null,'Motion')+'</div></div>'+
    '<div class="sky" tabindex="0" aria-label="Algorithm and chip. Drag to orbit, Shift-drag or Shift-arrows to pan, scroll to zoom.">'+
    '<canvas aria-hidden="true"></canvas><button class="problem" data-command="letters" aria-label="Inspect the example words"></button>'+
    Object.entries(levels).map(([id,name],i)=>'<button class="plane-label" data-level="'+id+'" style="--tone:'+colors[id]+'"><span>0'+(i+1)+'</span>'+name+'</button>').join('')+
    '</div><div class="cue"></div>'+player()+'</div>';
}
function explorer() {
  return '<div class="map-area"><div class="map-head"><b>'+icon('explorer')+' Execution map</b>'+
    '<div class="legend"><span>Shared</span><span>CPU</span><span>GPU</span><span>Other path</span></div></div>'+
    '<div class="graph">'+diagram(path)+'</div><div class="cue"></div>'+player()+binding(path)+recorded(path)+'</div>';
}
function render() {
  clearTimeout(timer);sky?.destroy();sky=null;disconnect?.();disconnect=null;
  const dark=flying();
  document.body.classList.toggle('flying',dark);
  document.title=views[state.view]+' · Levenshtein · Bouncy Balls';
  if(state.view==='times') {main.innerHTML=times(data,path,state.list,state.input);sync();return}
  if(state.view==='source') {showSource();return}
  main.innerHTML='<div class="'+(dark?'flight':'explore')+'">'+
    (dark?'':'<div class="intro"><div><h1>One source, many paths</h1><p>Follow a word pair through <a data-view="source">levenshtein.cpp</a> on different processors.</p></div>'+
    '<a class="primary" data-view="flight">'+icon('flight')+' Fly this path</a></div>')+
    pickers()+'<div class="workspace">'+(dark?chamber():explorer())+
    '<aside aria-label="Path inspector"><div id="inspector"></div></aside></div>'+(dark?'':comparison(path))+'</div>';
  if(dark) {
    sky=createSky($('.sky'),{manual:()=>{following=false;cameraButtons()},describe:cue,inspect,inspectFlow:flow});
    sky.arrange(state.layout==='planes');
    sky.motion(motion);
    cameraButtons();
  }
  refresh();schedule();
}

function codeLink(s) {
  if(readingMask()) s=s.lookup;
  return '<a data-view="source" class="code-link" title="Read the highlighted lines in the local source">'+icon('source')+
    '<code>'+s.fn+'</code><span>L'+s.lines.join('–')+' ↗</span></a>';
}
function pickStep() {
  return '<label class="inspect-select"><select id="decision" aria-label="Decision on this path">'+path.steps.map(s=>opt(s.id,s.id+' · '+s.title,state.id)).join('')+'</select>'+icon('down')+'</label>';
}
function inspector() {
  const t=path.target,s=current();
  const board=flying()?'':'<div class="cut-view"><div><span>'+t.name+'</span><small>'+chipSummary(t)+'</small></div><canvas aria-hidden="true"></canvas></div>';
  if(state.part) {
    const uses=path.steps.flatMap(step=>links.hardware[step.id].filter(e=>e.part===state.part).map(flow=>({...step,flow})));
    return '<div class="return">'+cmd('decision','Return to decision','prev','Decision')+'</div>'+board+chipPanel(t,state.part,uses);
  }
  if(state.level) {
    const ids=Object.keys(labels).filter(id=>id[0]===state.level);
    return '<div class="return">'+cmd('decision','Return to decision','prev','Decision')+'</div><section><h2>'+levels[state.level]+'</h2>'+
      '<p>Choose a decision on this plane. A dashed switch changes the example or processor to reach that branch.</p><div class="levels">'+
      ids.map(id=>'<button data-jump="'+id+'" class="'+(stepById(id)?'':'off')+'">'+id+' · '+labels[id]+'<small>'+
      (stepById(id)?.value||'Show another path ↗')+'</small></button>').join('')+'</div></section>';
  }
  if(state.flow) {
    const e=links.index[state.flow];
    return '<div class="return">'+cmd('decision','Return to decision','prev','Decision')+'</div><section><div class="eyebrow">'+ends(e)+'</div><h2>'+e.label+'</h2><p>'+e.detail+'</p>'+
      '<div class="levels">'+[e.from,e.to].map(id=>stepById(id)?'<button data-jump="'+id+'">'+id+' · '+labels[id]+' ↗</button>':'').join('')+
      (e.part?'<button data-resource="'+e.part+'">'+partName(e.part,t.gpu)+' ↗</button>':'')+'</div></section>';
  }
  const tracing=frame()&&!state.pin;
  const tabs='<div class="ins-tabs">'+cmd('decision','Inspect the selected decision','branch','Decision')+
    cmd('letters','Step through the word pair','words','Letters')+
    cmd('chip','Inspect hardware','chip','Hardware')+'</div>';
  const content=tracing?framePanel(trace,state.frame):
    '<section class="summary"><div class="eyebrow"><span>'+s.id+' · '+levels[s.id[0]]+'</span><span class="scope '+s.scope.toLowerCase()+'">'+s.scope+'</span></div>'+
    '<h2>'+s.title+'</h2><strong>'+s.value+'</strong><p>'+s.detail+'</p>'+alternatives(path,s)+'</section>';
  const f=signals(s);
  return tabs+content+codeLink(s)+board+(flying()&&!tracing&&['L1','L3','U2'].includes(s.id)?binding(path):'')+
    '<section class="signals"><h3>Hardware connections</h3>'+f.map(e=>'<button data-resource="'+e.part+'">'+
    '<span>'+partName(e.part,t.gpu)+'</span><b>'+(e.kind==='in'?'↑ ':e.kind==='out'?'↓ ':'◇ ')+e.label+'</b></button>').join('')+'</section>'+
    (flying()?'<section class="signals"><h3>Connected decisions</h3>'+links.edges.filter(e=>e.from===s.id||e.to===s.id).map(flowChip).join('')+'</section>':'');
}
function cue(e=null) {
  const el=$('.cue');
  if(!el)return;
  if(e) el.textContent=ends(e)+' · '+e.label+' — '+e.detail;
  else if(frame()) el.innerHTML='<b>'+frame().id+'</b> '+esc(frame().title)+' <span>'+esc(frame().detail)+'</span>';
  else el.innerHTML=icon('info')+(flying()?'Drag to orbit · Shift-drag to pan · Scroll to zoom · ← → to step':'Select a node to inspect it. Dimmed nodes switch paths. Use ← → to step.');
}
function cameraButtons() {
  for(const [id,on] of Object.entries({pan,follow:following,motion,planes:state.layout==='planes',tangle:state.layout==='tangle'}))
    $('[data-command="'+id+'"]').setAttribute('aria-pressed',String(on));
  $('.sky').classList.toggle('panning',pan);
}
function refresh(changed=new Set()) {
  const t=path.target,s=current(),f=frame();
  const active=new Set(path.steps.map(s=>s.id)), clients=path.steps.filter(s=>links.hardware[s.id].some(e=>e.part===state.part)).map(s=>s.id);
  const flows=state.part?clients.flatMap(id=>links.hardware[id].filter(e=>e.part===state.part)):
    state.level?[]:signals(s);
  const hot=state.part?[state.part]:flows.map(e=>e.part);
  if(sky) {
    $('.problem').innerHTML=strip(trace,state.frame??0);
    sky.update({target:t,active,edges:links.edges,flows,beat:f,playing,preview:s.id,selected:s.id,
      selectedLink:state.flow,parts:new Set(hot),hover:state.part,clients,group:Boolean(state.level),level:state.level,
      pinned:!state.level&&!state.part,changed,total:trace.total,
      names:Object.fromEntries(Object.entries(labels).map(([id,name])=>[id,id+' '+name+(active.has(id)?': '+stepById(id).value:' · Switch to a compatible path')]))});
  } else {
    const selected=graphFocus(path,s.id);
    for(const b of main.querySelectorAll('[data-branch]')) b.setAttribute('aria-pressed',String(b.dataset.branch===selected));
    for(const b of main.querySelectorAll('[data-compare]')) b.setAttribute('aria-pressed',String(b.dataset.compare===t.id && b.dataset.step===s.id));
  }
  refreshInspector(t,s,hot);
  const play=$('[data-command="play"]');
  play.setAttribute('aria-label',play.title=playing?'Pause trace':'Play trace');
  play.innerHTML=icon(playing?'pause':'play');
  $('.counter').textContent=(f?state.frame+1:0)+' / '+trace.frames.length;
  const slider=$('#progress');
  slider.max=trace.frames.length;slider.value=f?state.frame+1:0;
  slider.setAttribute('aria-valuetext',f?f.title:'Overview');
  cue();sync();
}

function refreshInspector(t,s,hot) {
  const old=$('#inspector');
  // Playback can continue behind a pinned inspector. Keep its scroller,
  // focus and native drop-down intact while the scene moves.
  const frameIndex=state.pin?null:state.frame;
  const key=[t.id,path.key,path.ordinal,s.id,state.level,state.part,state.flow,state.log,frameIndex].join('/');
  if(old.dataset.key===key) return;
  old.dataset.key=key;
  const timing=data.targets[t.id].times.standard.words;
  const focus=old.contains(document.activeElement)?document.activeElement.dataset.command:null;
  disconnect?.();disconnect=null;
  old.innerHTML='<div class="path-select"><span class="eyebrow">Current path <button data-command="map">↑ Back to map</button></span><label><select id="shape" aria-label="Switch to a compatible scan shape">'+pathOptions(path)+'</select>'+icon('down')+'</label>'+
    '<small>'+examples[path.key][1]+' · Distance '+path.record.distance+'</small>'+
    (state.log?cmd('decision','Return to decision',null,'← Decision'):
      cmd('record','Inspect recorded execution',null,path.pairs===1?'View trace ↓':'Pair '+path.pairLabel+' ↓'))+
    '</div>'+pickStep()+(state.log?recorded(path):inspector())+
    '<a class="timing" data-view="times" title="Measured over 2,556 pairs, not this example"><span>Standard list · 72 words'+(t.gpu?' · E6 kernel':'')+'</span><b>'+timing.us.toFixed(2)+' µs ↗</b></a>';
  const preview=$('.cut-view');
  if(preview)disconnect=cutaway(preview,t,hot,state.part,inspect);
  if(focus) old.querySelector('[data-command="'+focus+'"]')?.focus({preventScroll:true});
  old.parentElement.scrollTop=0;
  $('.ins-tabs [data-command="'+(frameIndex!==null?'letters':'decision')+'"]')?.setAttribute('aria-pressed','true');
}

function showSource() {
  const sections=sourceSections(path,current()),s=sections[state.section], [first,last]=s.lines;
  const code=source.trimEnd().split('\n').map((line,i)=>{
    const n=i+1, j=line.indexOf('//');
    const text=esc(j<0?line:line.slice(0,j)).replace(/\b(if|else|for|template|return|namespace|struct|using|const|auto|constexpr|static|void|bool|class|static_assert|typename|unsigned)\b/g,'<b>$1</b>');
    return '<div id="L'+n+'" class="'+(n>=first&&n<=last?'selected':'')+'"><span>'+n+'</span>'+text+(j<0?'':'<i>'+esc(line.slice(j))+'</i>')+'</div>';
  }).join('');
  main.innerHTML='<div class="intro"><div><h1>levenshtein.cpp</h1><p>Exact solver snapshot · E7 · <code>'+data.revision+'</code> · '+path.target.name+' · '+shapes[path.kind]+'</p></div>'+
    '<a class="primary" href="map/levenshtein.cpp" download>'+icon('save')+' Download source</a></div>'+
    '<div class="reader"><div class="code-head">'+pickStep()+'<span>L'+first+'–'+last+'</span><a data-view="explorer">Explorer ↗</a><a data-view="flight">Flight ↗</a></div>'+
    '<div class="sections">'+sections.map((entry,i)=>'<button data-section="'+i+'" aria-pressed="'+(i===state.section)+'">'+esc(entry.fn)+'</button>').join('')+'</div>'+
    '<pre tabindex="0" aria-label="Levenshtein source">'+code+'</pre></div>';
  const pre=$('.reader pre');
  pre.scrollTop=$('#L'+first).offsetTop-75;
  sync();
}

function command(id) {
  switch(id) {
    case 'record':
      if(flying()) {clearFocus();state.pin=state.log=true;refresh()}
      $('.rec-log').focus({preventScroll:true});
      $('.rec-log').scrollIntoView({block:'nearest'});
      break;
    case 'map': $('.workspace').scrollIntoView();break;
    case 'undo': if(previous)change(previous.path,previous.id,state.log);break;
    case 'back': step(-1);break;
    case 'forward': step(1);break;
    case 'play': toggle();break;
    case 'restart': playing=false;clearFocus();state.frame=null;state.id='P1';schedule();refresh();break;
    case 'decision': clearFocus();if(playing)state.pin=true;else state.frame=null;refresh();break;
    case 'letters': clearFocus();seek(state.frame??Math.max(0,trace.frames.findIndex(f=>f.id===state.id)));break;
    case 'chip': inspect(signals(current())[0].part);break;
    case 'focus': if(sky) {following=false;sky.focus(state.part||state.id);cameraButtons()} else go('flight');break;
    case 'planes': case 'tangle': state.layout=id;sky.arrange(id==='planes');cameraButtons();sync();break;
    case 'motion': motion=!motion;sky.motion(motion);cameraButtons();break;
    case 'pan': pan=!pan;cameraButtons();break;
    case 'reset': following=false;pan=false;sky.reset();cameraButtons();break;
    case 'plus': case 'minus': sky.zoom(id==='plus'?1.22:1/1.22);break;
    case 'follow': following=!following;if(following)sky.follow(frame()?.id||state.id);else sky.hold();cameraButtons();break;
  }
}
function initEvents() {
  $('.skip').onclick=e=>{e.preventDefault();main.focus()};
  $('nav').innerHTML=Object.entries(views).map(([v,name])=>'<a data-view="'+v+'">'+icon(v)+name+'</a>').join('');
  $('#copy').innerHTML=icon('share')+'<span>Copy link</span>';
  $('#copy').onclick=async()=>{
    try {await navigator.clipboard.writeText(location.href);notify('Link copied · opens paused')}
    catch {window.prompt('Copy this link',location.href)}
  };
  document.addEventListener('click',event=>{
    const button=event.target.closest('button,a');
    if(!button || event.defaultPrevented) return;
    const d=button.dataset;
    if(d.view) {
      if(event.metaKey||event.ctrlKey||event.shiftKey||event.altKey) return;
      event.preventDefault();go(d.view);
    } else if(d.section) {state.section=Number(d.section);showSource()}
    else if(d.command) command(d.command);
    else if(d.pair!==undefined) {
      change(getPath(path.target,path.key,Number(d.pair)),'L1',state.log);
    } else if(d.mode) change(getPath(targets[machines[path.target.host].ids[d.mode]],path.key,path.ordinal));
    else if(d.node||d.jump) choose(d.node||d.jump);
    else if(d.chip||d.resource) inspect(d.chip||d.resource);
    else if(d.level) {clearFocus();state.pin=true;state.level=d.level;refresh()}
    else if(d.flow) flow(d.flow);
    else if(d.branch) {
      if(button.classList.contains('active')) choose(d.step);
      else {
        const p=branchPath(path,d.branch);
        if(p) change(p,d.step);
      }
    } else if(d.compare) {
      change(getPath(targets[d.compare],path.key,path.ordinal),d.step);
      $('.workspace').scrollIntoView();
    } else if(d.target) {
      previous={path,id:state.id};setPath(getPath(targets[d.target],path.key,path.ordinal));
      clearFocus();state.frame=null;state.id='L1';go('explorer');
    } else if(d.list||d.input) {
      if(d.list) state.list=d.list;
      if(d.input) state.input=d.input;
      render();
      main.querySelector(d.list?'[data-list="'+state.list+'"]':'[data-input="'+state.input+'"]').focus({preventScroll:true});
    }
    if(!event.detail && !button.isConnected) {
      const key=['section','mode','pair','branch','command','resource'].find(k=>d[k]);
      const replacement=key?main.querySelector('[data-'+key+'="'+d[key]+'"]'):null;
      (replacement||$('#decision'))?.focus({preventScroll:true});
    }
    if((d.compare||d.branch||d.node||d.level||d.chip||d.flow||button.closest('.binding')||d.command==='letters') && matchMedia('(max-width: 985px)').matches)
      $('.workspace aside')?.scrollIntoView();
  });
  main.addEventListener('change',e=>{
    const {id,value}=e.target;
    const focused=document.activeElement===e.target;
    if(id==='machine')change(getPath(targets[machines[value].ids[path.target.mode]],path.key,path.ordinal));
    if(id==='example')change(getPath(path.target,value));
    if(id==='shape')change(findPath(path,p=>p.kind===value),'L1',state.log);
    if(id==='alternative') {
      const [target,key,pair]=value.split(':');
      change(getPath(targets[target],key,Number(pair)),state.id);
    }
    if(id==='decision')choose(value);
    if(focused&&id&&!e.target.isConnected) (document.getElementById(id)||$('#decision'))?.focus({preventScroll:true});
  });
  main.addEventListener('input',e=>{
    if(e.target.id!=='progress')return;
    clearFocus();
    if(e.target.value==='0')command('restart');else seek(e.target.value-1);
  });
  document.addEventListener('keydown',e=>{
    if(!['explorer','flight'].includes(state.view)||e.defaultPrevented||e.metaKey||e.ctrlKey||e.altKey||e.shiftKey||
      e.target.matches('select,textarea,input:not([type=range]),[contenteditable]'))return;
    if(e.key==='ArrowRight'||e.key==='ArrowLeft') {
      e.preventDefault();step(e.key==='ArrowRight'?1:-1);
    } else if(e.code==='Space'&&!e.target.closest('a,button,input')) {
      e.preventDefault();toggle();
    }
  });
  window.addEventListener('hashchange',read);
}
async function load(file) {
  const r=await fetch(new URL(file,import.meta.url));
  if(!r.ok)throw Error('Missing '+file);
  return file.endsWith('.json')?r.json():r.text();
}
try {
  const [results,code,captures]=await Promise.all([load('measurements.json'),load('levenshtein.cpp'),load('captures.json')]);
  data=results;source=code;
  setCaptures(captures,data.sha256);
  initEvents();read();
} catch(error) {
  main.innerHTML='<p class="loading">Could not load the solver. Serve the docs directory over HTTP and reload. <a href="classic/">Open Classic ↗</a></p>';
  console.error(error);
}
