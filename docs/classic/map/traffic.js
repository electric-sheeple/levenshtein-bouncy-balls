import {hardwareFlows} from './flows.js';
import {linksFor} from './switches.js';
import {partName} from './diagram.js';
import {packedSource} from './notes.js';

// The three consumers (scene, live caption, inspector) share endpoints and
// direction. "Use" and "choice" do not carry a traveling token.
export const ink={in:'#62eaff',out:'#ffbf72',use:'#c4a4ff',choice:'#a6bad7',skip:'#46f3cf'};
const types={in:'Input',out:'Output',use:'Resource',choice:'Constraint',data:'Data',skip:'Shortcut'};

export function traffic(path,mode) {
  const {route,target:t,values}=path;
  const edges=linksFor(route,t.gpu).map(e=>({...e,key:e.from+'-'+e.to}));
  const first=route==='a2'?'P3':'P1';
  edges.push({from:'Words',to:first,id:first,key:'Words-'+first,kind:'data',label:'Input words',
    detail:first==='P3'?'The job reads the lengths of its two words to choose the pattern and the text.':
      route==='mp' && mode==='repeat'?'Identical input lets the planner reuse its recorded shortcut decisions.':
      'Check whether either word consists entirely of one repeated byte before doing a full scan.'});
  const hardware={};
  for(const id of Object.keys(values)) {
    hardware[id]=hardwareFlows(id,route,t,mode).map(f=>{
      const name=partName(f.part,t.gpu);
      return {...f,id,key:id+'-'+f.part,kind:f.direction,
        from:f.direction==='in'?name:id,to:f.direction==='in'?id:name};
    });
  }
  const lines=[...Object.values(hardware).flat(),...edges];
  return {edges,hardware,byKey:Object.fromEntries(lines.map(e=>[e.key,e]))};
}

// The lesson is one small, unresolved pair. Don't demonstrate a shortcut,
// multi-block carry or panel transfer that this pair never needs.
export function exampleLinks(links,path,id,mode) {
  const mp=path.route==='mp', gpu=path.target.gpu;
  const list=links.hardware[id];
  if(id==='P1') {
    const host=gpu && path.route!=='a2';
    const saved=mp && mode==='repeat';
    const base=list.find(e=>e.part===(host?'host':'memory'));
    return [{...base,kind:host?'use':'in',
      from:host?'P1':partName('memory',gpu),to:host?'Host planner':'P1',label:saved?'Plan check':host?'Run test':'Run flags',
      detail:saved?'The plan marks this pair for a scan. There is no saved answer for it.':
        'Neither word consists of one repeated byte, so this test does not return a distance.'}];
  }
  if(id==='L4') return [{...list.find(e=>e.part==='registers'),
    detail:'One block holds the entire pattern. The lane keeps the column differences locally, with no carry to another lane.'}];
  if(id==='L7' && path.route==='c') return list.filter(e=>e.part!=='cache');
  if(id==='R1' && mp && gpu) return list.filter(e=>e.part!=='lanes');
  return list;
}

export function ends(e) {
  const connector=e.kind==='use'?' uses ':e.kind==='choice'?' constrains ':' → ';
  return e.from+connector+e.to;
}

export function flowChip(e) {
  return `<button data-flow="${e.key}" class="flow-item ${e.kind}" title="${e.detail}">
    <span>${ends(e)}</span><b>${e.label}</b></button>`;
}

export function linkTip(e) {
  return `<strong>${ends(e)} · ${e.label}</strong><span>${e.detail}</span>`;
}

export function flowPanel(id,selected,links,path,c,hardware) {
  const mp=path.route==='mp' && path.target.gpu && id==='J7';
  const lines=links.edges.filter(e=>e.from===id || e.to===id);
  const item=e=>`<button class="flow-detail ${e.kind}" data-flow="${e.key}" aria-pressed="${selected===e.key}">
    <span><b>${e.label}</b><small>${types[e.kind]}</small></span><strong>${ends(e)}</strong>${e.detail}</button>`;
  const picked=[...hardware,...lines].find(e=>e.key===selected);
  const section=(title,rows)=>{
    const rest=rows.filter(e=>e!==picked);
    return rest.length?`<h3>${title}</h3>${rest.map(item).join('')}`:'';
  };
  return `<section class="flow-panel"><div class="f-line"><button data-jump="${id}">${id} · ${c.title} ↗</button>
    <button data-panel="flow">All links</button></div>
    ${picked?item(picked):'<p class="f-note">Arrows show which way a value moves. Dashes show resource use or a constraint, not a transfer.</p>'}
    ${mp?`<p>First the host builds or reuses the plan. Inside the kernel, the grid supplies a coordinate, not a pair. For a packed wave:</p>
      <code>wave = waves[warp index]<br>group = floor(lane ID / group width)<br>pair = table[wave.base + group]</code>
      <p class="f-note">A tall task instead takes one whole warp.
        <a href="${packedSource}#L919-L949">Wave kernel ↗</a></p>`:''}
    ${section('Hardware',hardware)}
    ${section('Between decisions',lines)}
    <p class="f-note">These are logical dependencies, not measured bus traffic.</p>
    </section>`;
}
