import {icon} from './icons.js';
import {examples,findPath,getPath,labels,machines,modes,rankedPaths,shapes,targets} from './model.js';
import {drawBoard} from './board.js';
import {perspective,chipCorners} from './camera.js';
import {partName} from './diagram.js';

// The schematic compresses detail decisions into their enclosing operations.
// Coordinates are diagram units; the SVG and its HTML buttons share a grid.
export function diagram(path) {
  const {family:f,kind,target:t,skip,clip}=path;
  const branch=t.gpu?'gpu':'cpu',scan=!skip, masks=kind!=='run';
  const nodes=[
    ['entry',400,44,'branch','Pair domain','solve','P2',true,'shared'],
    ['cpu',237,134,'chip','CPU tiles','packs::schedule','J2',!t.gpu,'cpu'],
    ['gpu',563,134,'gpu','GPU warps','warps::schedule','J2',t.gpu,'gpu'],
    ['run',106,228,'run','Run count','count_runs','R1',f==='run','shared'],
    ['short',302,228,'short','Short row','short_row','L1',f==='short','shared'],
    ['columns',498,228,'columns',f==='range'?'Check batch':'Columns',f==='range'?'Tile::scan':'Tile::columns','L1',f==='columns'||f==='range','cpu'],
    ['staged',694,228,'staged','Staged scan','Stripe::staged','L1',f==='staged','shared'],
    ['masks',302,321,'mask','Match masks','MatchRows','U1',masks,'shared'],
    ['bounds',568,321,'clip',kind==='disjoint'?'Range test':'Clipping',kind==='disjoint'?'Tile::scan':'Corridor',kind==='disjoint'?'L4':'U4',clip||kind==='disjoint',kind==='disjoint'?'cpu':'shared'],
    ['sweep',400,413,'scan','Myers update','Stripe::sweep','U2',scan,'shared'],
    ['result',400,505,'output','Write distance','Triangle::put','R2',true,'shared']
  ];
  const byKey=Object.fromEntries(nodes.map(n=>[n[0],n]));
  const chosen=f==='range'?'columns':f;
  const edges=[];
  function link(from,to,active,d) {
    const [,x,y]=byKey[from], [,u,v]=byKey[to];
    edges.push({on:active,d:d||'M'+x+' '+y+' C'+x+' '+(y+74)+' '+u+' '+(v-74)+' '+u+' '+v});
  }
  for(const name of ['cpu','gpu']) {
    link('entry',name,name===branch);
    for(const to of ['run','short','columns','staged']) {
      if(name==='gpu' && to==='columns') continue;
      const [,x,y]=byKey[name], [,u,v]=byKey[to], pass=name==='cpu'?174:186;
      link(name,to,name===branch&&to===chosen,
        'M'+x+' '+y+' V'+(pass-15)+' Q'+x+' '+pass+' '+(x+Math.sign(u-x)*15)+' '+pass+
        ' H'+(u-Math.sign(u-x)*15)+' Q'+u+' '+pass+' '+u+' '+(pass+15)+' V'+v);
    }
  }
  for(const n of ['short','columns','staged']) link(n,'masks',chosen===n);
  link('masks','sweep',scan);
  link('masks','bounds',clip||kind==='disjoint','M302 321H568');
  link('bounds','sweep',clip);
  link('run','result',kind==='run','M106 228V481Q106 505 130 505H400');
  if(kind==='disjoint') link('bounds','result',true,'M568 321V485Q568 505 548 505H400');
  link('sweep','result',scan);
  const links=edges.sort((a,b)=>a.on-b.on).map(e=>'<path class="'+(e.on?'lit':'idle')+'" d="'+e.d+'"/>'+
    (e.on?'<circle class="runner" r="4"><animateMotion dur="2.6s" repeatCount="indefinite" path="'+e.d+'"/></circle>':'')).join('');
  return '<div class="tree"><svg viewBox="0 0 800 550" preserveAspectRatio="none" aria-hidden="true">'+links+'</svg>'+
    nodes.map(([key,x,y,art,title,fn,id,on,scope])=>{
      const dest=on?'Inspect '+title:'Follow '+title+' by changing '+(key==='cpu'||key==='gpu'?'execution mode':'the example or processor');
      return '<button class="junction '+scope+(on?' active':'')+'" data-branch="'+key+'" data-step="'+id+
        '" style="left:'+x/8+'%;top:'+y/5.5+'%" aria-label="'+dest+'" title="'+dest+'">'+icon(art)+
        '<span>'+title+'<small>'+fn+'</small></span></button>';
    }).join('')+'</div>';
}

export function branchPath(p,key) {
  if(key==='cpu'||key==='gpu') return findPath(p,q=>q.target.gpu===(key==='gpu'));
  if(key==='sweep'||key==='masks') return findPath(p,q=>!q.skip);
  if(key==='bounds') return findPath(p,q=>q.clip);
  return findPath(p,q=>q.family===key);
}
export function graphFocus(path,id) {
  const {target,kind,skip}=path;
  if(id[0]==='P') return 'entry';
  if(id[0]==='J') return target.gpu?'gpu':'cpu';
  if(id==='L4'||id==='U4') return 'bounds';
  if(id[0]==='L'||id==='U5') return path.family==='range'?'columns':path.family;
  if(id==='U1') return 'masks';
  if(id[0]==='U') return 'sweep';
  if(id==='R1'&&skip) return kind==='run'?'run':'bounds';
  return 'result';
}

function changes(p,alt) {
  const names=[];
  if(alt.target.host!==p.target.host || p.target.gpu!==alt.target.gpu) names.push(alt.target.name);
  if(p.target.mode!==alt.target.mode && !alt.target.gpu) names.push(modes[alt.target.mode]);
  if(alt.key!==p.key) names.push(examples[alt.key][0]);
  else if(alt.ordinal!==p.ordinal) names.push('pair '+alt.pairLabel);
  return names.length?' → '+names.join(' · '):'';
}
export function pathOptions(p) {
  return Object.entries(shapes).map(([id,name])=>{
    const alt=findPath(p,q=>q.kind===id);
    return '<option value="'+id+'" '+(id===p.kind?'selected':'')+'>'+name+changes(p,alt)+'</option>';
  }).join('');
}

// Show one attainable example for each value, not independent knobs that
// could produce combinations the C++ dispatch would never reach.
export function alternatives(path,step) {
  if(['L1','R2'].includes(step.id)) return ''; // Use the path selector or distance triangle.
  const seen=new Set([step.value]), options=[];
  for(const p of rankedPaths(path)) {
    const s=p.steps.find(s=>s.id===step.id);
    if(!s || seen.has(s.value)) continue;
    seen.add(s.value);
    options.push('<option value="'+p.target.id+':'+p.key+':'+p.ordinal+'">'+s.value+changes(path,p)+'</option>');
  }
  return !options.length?'':'<label class="inspect-select alternatives">'+
    '<select aria-label="Change this decision using a compatible path" id="alternative">'+
    '<option value="" disabled selected>Switch to another value…</option>'+
    options.join('')+'</select>'+icon('down')+'</label>';
}

export function binding(path) {
  const stripe=path.stripe;
  if(!stripe) return '<div class="binding"><b>No call to Stripe::sweep</b><p>'+
    (path.kind==='run'?'Count the repeated byte in its partner.':'No text byte lies in the pattern group’s range.')+
    ' <button data-jump="R1">See the shortcut ↗</button></p></div>';
  const fields=(id,name,values)=>'<button data-jump="'+id+'"><code><b>'+name+'</b>{ '+
    Object.entries(values).map(([field,value])=>'.'+field+' = '+value).join(', ')+' }</code></button>';
  return '<div class="binding"><b>Arguments to Stripe</b> <span>· first sweep, non-default fields</span>'+
    fields('L3','Placement',stripe.placement)+fields('U2','Schedule',stripe.schedule)+
    (path.record.sections.some(s=>s[5]!==path.record.schedule.bytes)?'<p>A one-byte sweep handles the remainder.</p>':
     path.record.sections.some(s=>s[4]!==path.record.placement.blocks)?'<p>The live block count changes between sections.</p>':'')+'</div>';
}

export function comparison(path) {
  const machine=machines[path.target.host];
  const paths=machine.ids.map(id=>getPath(targets[id],path.key,path.ordinal));
  const headings=paths.map(({target:t})=>'<th scope="col">'+modes[t.mode]+'<small>'+
    (t.gpu?t.name:t.name+' · '+t.workers+(t.workers===1?' worker':' workers'))+'</small></th>').join('');
  const rows=Object.entries(labels).map(([id,label])=>{
    const cells=paths.map(p=>p.steps.find(s=>s.id===id));
    if(!cells.some(Boolean)) return '';
    const same=cells.every(s=>s?.value===cells[0]?.value);
    return '<tr data-row="'+id+'"><th scope="row"><small>'+id+'</small>'+label+'</th>'+
      cells.map((s,i)=>'<td>'+(s?'<button data-compare="'+machine.ids[i]+'" data-step="'+id+'">'+s.value+
        '</button>':'<span aria-label="Not used">—</span>')+'</td>').join('')+
      '<td class="diff">'+(same?'Same':'Changes')+'</td></tr>';
  }).join('');
  return '<section class="compare"><h2>Same input, three paths</h2><p>'+examples[path.key].join(' · ')+
    '. Select a value to inspect the decision. A dash means this pair skips it.</p>'+
    '<table><thead><tr><th scope="col">Decision</th>'+headings+'<th scope="col">Setting</th></tr></thead><tbody>'+rows+
    '</tbody></table><p>The same output slot is selected in all three runs. Letter playback computes exact prefix distances, not processor ticks. '+
    'Colors on the map identify shared and device-specific functions; the inspector shows the code making each choice.</p></section>';
}

// Same symbolic board and hit regions as Flight, seen from above.
export function cutaway(box,target,hot,selected,inspect) {
  const canvas=box.querySelector('canvas'), ctx=canvas.getContext('2d');
  let regions=[];
  function draw() {
    const w=box.clientWidth,h=box.clientHeight;
    if(!w||!h) return;
    const dpr=Math.min(devicePixelRatio,2);
    canvas.width=w*dpr;canvas.height=h*dpr;ctx.scale(dpr,dpr);
    const {project,sx:scale}=perspective({yaw:.25,pitch:.6,distance:11.5},chipCorners,
      {cx:w*.5,cy:h*.5,w:Math.min(w*.95,h*2.55),h:h*.94});
    regions=[];
    drawBoard(ctx,project,{...target,active:new Set(hot),hover:selected,scale,regions});
  }
  const obs=new ResizeObserver(draw);obs.observe(box);draw();
  function at(e) {
    const rect=canvas.getBoundingClientRect(), r=canvas.width/rect.width;
    return regions.findLast(o=>ctx.isPointInPath(o.face,(e.clientX-rect.x)*r,(e.clientY-rect.y)*r))?.id;
  }
  canvas.onpointermove=e=>{
    const id=at(e);
    canvas.style.cursor=id?'pointer':'default';
    canvas.title=id?'Inspect '+partName(id,target.gpu):'';
  };
  canvas.onclick=e=>{const id=at(e);if(id)inspect(id)};
  return ()=>obs.disconnect();
}
