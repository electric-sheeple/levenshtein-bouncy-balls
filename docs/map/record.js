import {kindFor,shapes} from './model.js';
import {icon} from './icons.js';

// Triangle::put stores the pairs in original input order, not execution order.
function triangle({capture:{pairs},words,ordinal}) {
  const kinds=pairs.map(pair=>kindFor(pair)), names=[...new Set(kinds)];
  const legend=names.map((kind,i)=>'<span class="rec-k'+i+'">'+
    kinds.filter(k=>k===kind).length+' × '+shapes[kind]+'</span>').join('');
  const axes=words.slice(1).map((_,i)=>'<span style="grid-area:1/'+(i+2)+'">'+(i+1)+'</span>'+
    '<span style="grid-area:'+(i+2)+'/1">'+i+'</span>').join('');
  const cells=pairs.map(({pattern,text,distance},slot)=>{
    const a=Math.min(pattern,text), b=Math.max(pattern,text), kind=kinds[slot];
    const label='Words '+a+' and '+b+': distance '+distance+' · '+shapes[kind]+' · output '+slot;
    return '<button type="button" class="rec-k'+names.indexOf(kind)+'" style="grid-area:'+(a+2)+'/'+(b+1)+
      '" data-pair="'+slot+'" aria-pressed="'+(slot===ordinal)+'" aria-label="'+label+'" title="'+label+'">'+distance+'</button>';
  }).join('');
  return '<div class="rec-pairs"><b>Select a pair</b> · distances by word index'+
    '<div class="rec-grid" role="group" aria-label="Select a pair by original word index" style="--n:'+(words.length-1)+'">'+
    axes+cells+'</div><div class="rec-key">'+legend+'</div></div>';
}

function frontier({sample,target},pair) {
  if(!pair.sections.some(s=>s[6])) return '';
  const m=sample.pattern.length, n=sample.text.length;
  // Omit SIMD padding. Each cut visits a disjoint region of this pair.
  const cuts=pair.sections.map(([a,b,x,y,,,cap])=>[Math.min(a,m),Math.min(b,m),Math.min(x,n),Math.min(y,n),cap]);
  const area=cuts.reduce((sum,[a,b,x,y])=>sum+(b-a)*(y-x),0);
  if(area===m*n) return '';
  const caps=cuts.map(c=>c[4]).filter(Boolean);
  const unit=target.gpu?'panel':'text cut';
  const last=cuts.at(-1);
  const note=target.gpu?'Last panel: '+(last[3]-last[2])+' / '+n+' bytes':((1-area/(m*n))*100).toFixed(1)+'% of cells skipped';
  const ranges=cuts.map(([a,b,x,y,cap])=>'<tr><td>['+a+', '+b+')</td><td>['+x+', '+y+')</td><td>'+(cap||'—')+'</td></tr>').join('');
  const rects=cuts.map(([a,b,x,y,cap],i)=>{
    // Give each GPU panel its own band: the final one may be just one row.
    const top=target.gpu?i/cuts.length:a/m, bottom=target.gpu?(i+1)/cuts.length:b/m;
    return '<rect x="'+100*x/n+'" y="'+100*top+'" width="'+100*(y-x)/n+'" height="'+100*(bottom-top)+'">'+
      '<title>Rows ['+a+', '+b+') · text ['+x+', '+y+') · cap '+(cap||'—')+'</title></rect>';
  }).join('');
  return '<div class="rec-front"><div><b>Live frontier</b><span>'+note+'</span></div>'+
    '<svg viewBox="0 0 100 100" preserveAspectRatio="none" aria-hidden="true">'+rects+'</svg>'+
    '<div><span>'+(target.gpu?'One band per panel':m+' pattern rows')+' ↓</span><span>'+n+' text bytes →</span></div>'+
    '<details><summary>'+cuts.length+' '+unit+'s · cost cap '+caps[0]+
      (caps.at(-1)!==caps[0]?' → '+caps.at(-1):'')+'</summary>'+
    'The cap bounds the distance from above. Cells outside the shaded spans can’t improve it. End indices are exclusive.'+
    '<table aria-label="Recorded live intervals at entry"><thead><tr><th>Rows</th><th>Text bytes</th><th>Cap</th></tr></thead>'+
    '<tbody>'+ranges+'</tbody></table></details></div>';
}

// Do not confuse the writer, the threads building a table and the elements
// contributing to a score. They occupy three different index spaces.
function contributors({record:r,target,capture}) {
  const mask=r.maskLanes, n=target.gpu?capture.threads:r.lanes;
  const workers=new Set(mask).size;
  const coverage=r.positions.length===n?'all '+n:r.positions.length>4?
    r.positions[0]+'–'+r.positions.at(-1):r.positions.join(' + ');
  const bars=Array.from({length:n},(_,i)=>'<i class="'+(r.positions.includes(i)?'on':'')+
    '" title="'+(target.gpu?'Warp lane ':'SIMD element ')+i+'"></i>').join('');
  const score=!r.positions.length?'<div>No sweep · exact shortcut</div>':
    '<div>Score from '+(target.gpu?'warp lane':'SIMD element')+(r.positions.length===1?'':'s')+
    ' <b>'+coverage+'</b></div>'+
    '<div class="rec-lanes" aria-hidden="true">'+bars+'</div>';
  const build=r.hit?'Mask table reused · no build':!mask.length?'No mask table':
    '<details><summary>Mask build · '+mask.length+' item'+(mask.length===1?'':'s')+' on '+workers+
    ' thread'+(workers===1?'':'s')+'</summary>For each <code>makeIdxMap</code> item, starting at index 0, '+
    'these are the thread IDs observed while building the first mask table.'+
    '<div class="rec-items">'+mask.map((lane,i)=>'<code title="Item '+i+' → thread '+lane+'">'+lane+'</code>').join('')+
    '</div></details>';
  return '<div class="rec-roles">'+score+build+'</div>';
}

export function recorded(path) {
  const {capture:{blocks,threads,pairs},ordinal,target}=path;
  const pair=pairs[ordinal], {pattern,text,distance,job,worker,lane}=pair;
  const writer=target.gpu?'Rank '+job+' · block '+worker+' · writer lane '+lane:'Tile '+job+' · worker '+worker;
  return '<section class="rec-log" tabindex="-1" aria-label="Recorded execution">'+
    '<div class="rec-top"><h3>'+icon('output')+'Recorded execution</h3>'+
    '<span>'+blocks+' block'+(blocks===1?'':'s')+' × '+threads+' thread'+(threads===1?'':'s')+'</span></div>'+
    '<div class="rec-body">'+(pairs.length>1?triangle(path):'')+
    '<div class="rec-route"><div><b>Pattern '+pattern+' × text '+text+'</b> · '+shapes[path.kind]+'</div>'+
    '<div class="rec-write">'+writer+' <code>out['+ordinal+'] = '+distance+'</code></div>'+
    contributors(path)+frontier(path,pair)+'</div></div>'+
    '<div class="rec-note">Recorded by an instrumented E7 build. Letter playback is calculated separately. '+
    '<a href="map/captures.json" download>Trace data ↓</a></div></section>';
}
