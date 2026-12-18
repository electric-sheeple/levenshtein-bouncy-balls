// The same mathematical problem as the benchmark, on an isolated pair small
// enough to see. These examples have no runs, disjoint alphabets or subsequences.
import {distances} from './examples.js';

export const examples = [['kitten','sitting'],['flame','lamp'],['sunday','saturday']];
const range=n=>Array.from({length:n},(_,i)=>i);

// Recover one shortest path for teaching. The timed implementations never
// need this path: they only return the bottom-right distance.
function alignment(rows,cols,d) {
  let i=rows.length, j=cols.length;
  const steps=[];
  while(i || j) {
    const diagonal=i && j && d[i][j]===d[i-1][j-1]+Number(rows[i-1]!==cols[j-1]);
    const up=!diagonal && i && d[i][j]===d[i-1][j]+1;
    steps.push({i,j,a:diagonal || up ? rows[i-1] : '·',b:up?'·':cols[j-1]});
    if(diagonal || up) i--;
    if(!up) j--;
  }
  return steps.reverse();
}

export function lesson(route,gpu,example,mode='changed') {
  const [from,to]=examples[example];
  const numeric=route==='c';
  // The implementations do not all put the shorter word on the same axis.
  // Follow each backend's orientation, but expose a common prefix grid.
  const longer=route==='a2' || (route==='mp' && gpu) || (numeric && !gpu);
  const transposed=(from.length>to.length)!==longer;
  const [rows,cols]=transposed?[to,from]:[from,to];
  const d=distances(rows,cols);
  const steps=alignment(rows,cols,d);
  const m=rows.length,n=cols.length,total=d[m][n];
  const schedule={
    a1:['J1','L1','One text owns the comparison.','Guard bits separate short patterns sharing a lane.'],
    b:['J1','L1','Put this pair in a tile.','Pack the short pattern with guard bits between words.'],
    a2:gpu?['J7','L4','One block owns this pair.','One 32-bit block holds all the rows. No cross-lane carry here.']
          :['J4','L4','A worker claims this rank.','All rows fit in one 64-bit block of a wavefront.'],
    c:gpu?['J7','L7','The pair fits in a warp slot.','The host groups this short pair with up to three other warp-sized jobs.']
         :['J5','L6','A worker claims this batch.','Short pairs use one lane each. Tiles hold numeric scores.'],
    mp:gpu?['J7','L4','Find the pair on the GPU','One lane holds all these rows. No carry passes to a neighbor.']
          :['J1','L1','Group patterns sharing this text.','A single 8-bit lane can hold this pattern.'],
  }[route];
  const packed=route==='mp' && gpu, reuse=route==='mp' && mode==='repeat';
  const check={id:'P1',j:0,title:packed?'Check the pair on the host':'Check the pair',
    text:reuse?'The saved plan has no shortcut for this pair. It still needs a scan.':
      'Neither word is a repeated letter. No shortcut settles this pair, so we need a scan.'};
  const job={id:schedule[0],j:0,title:reuse && !gpu?'Use the saved text batch':schedule[2],text:packed?
    'The warp index picks a wave. The lane group picks a slot in its pair table.':
    'Rows: '+rows+'. Read '+cols+' across the columns.'};
  const lanes={id:schedule[1],j:0,title:'Lay out '+m+' rows',text:schedule[3]};
  // Host planning and device indexing are distinct. A2, unlike MP, tests
  // runs inside the job. The short C GPU path assigns its warp on the host.
  const frames=packed?[check,{id:'J1',j:0,title:reuse?'Reuse the wave plan':'Build the wave plan',
    text:reuse?'The host verifies the input. The GPU already has the pair table.':
      'The host groups compatible pairs into waves and uploads the table.'},job,lanes]:
    route==='a2'?[job,check,lanes]:route==='c' && gpu?[check,lanes,job]:[check,job,lanes];
  for(let j=1;j<=n;j++) {
    const byte=cols[j-1];
    const hits=range(m).map(i=>rows[i]===byte);
    const matches=range(m).filter(i=>hits[i]).map(i=>i+1);
    const deltas=range(m).map(i=>d[i+1][j]-d[i][j]);
    const match=matches.length?'Match row'+(matches.length>1?'s ':' ')+matches.join(', '):'No matching row';
    const position='“'+byte+'” · '+j+' / '+n;
    const method={a1:'Look up the byte mask.',b:'Look up the byte mask.',
      a2:'Intersect the two half-byte masks.',c:'Compare bytes inside the tile.',mp:'Look up the byte class.'}[route];
    frames.push({id:'U3',compare:true,j,byte,hits,title:'Compare '+position,text:method+' '+match+'.'});
    frames.push({id:'U1',j,byte,hits,deltas,title:'Update '+position,
      text:'Bottom cell: '+d[m][j-1]+' → '+d[m][j]+'. Distance from '+rows+' to '+cols.slice(0,j)+': '+d[m][j]+'.'});
  }
  const last=frames.at(-1), rises=last.deltas.filter(v=>v>0).length, falls=last.deltas.filter(v=>v<0).length;
  frames.push({...last,id:'R1',byte:null,title:'Recover the distance',
    text:numeric?m+' + '+n+' − '+(m+n-total)+' = '+total+'. Subtract the final score from the sum of the lengths.':
      n+' + '+rises+' − '+falls+' = '+total+'. Add rises and subtract falls down the last column.'});
  frames.push({...last,id:'R2',byte:null,title:'Write '+total+' to the pair’s slot',
    text:'The solver returns a distance. The highlighted edits show one way to get there.'});
  for(const frame of frames) {
    frame.duration=frame.byte?1800:3300;
    frame.reusePlan=reuse && frame.id==='J1';
  }
  return {route,numeric,rows,cols,from,to,transposed,example,steps,d,total,frames};
}

// Keep the original direction in the sky even when the implementation
// transposes the matrix. A gap isn't a character and never gets a mask bit.
export function wordStrip(l,f) {
  return `<span class="alignment">${l.steps.map(({a,b,j})=>{
    const rowHit=f.byte && a===f.byte, cursor=f.byte && j===f.j && b!=='·';
    const first=`<b class="${rowHit?'hit':''}">${a}</b>`,second=`<b class="${cursor?'reading':''}">${b}</b>`;
    return `<span class="${a!==b?'edit':''}">${l.transposed?second:first}<i></i>${l.transposed?first:second}</span>`;
  }).join('')}</span><span class="distance"><b>${l.total}</b> edits<small>Trace letters ↗</small></span>`;
}

export function letterPanel(l) {
  return `<section class="letters"><div class="f-line"><h2>Trace the letters</h2>
    <select id="example-pair" aria-label="Example word pair">${examples.map(([a,b],i)=>
      `<option value="${i}" ${l.example===i?'selected':''}>${a} → ${b}</option>`).join('')}</select></div>
    <p class="f-note">Select a cell to compare its three inputs. ${l.transposed?'The scan swaps the words. Distance is symmetric.':'Read the second word from left to right.'}</p>
    <div class="letter-steps"><button data-command="playTrace"></button>
      <button data-command="prev" aria-label="Previous step" aria-keyshortcuts="ArrowLeft" title="Previous step (←)">‹</button>
      <input id="letter-step" type="range" min="0" max="${l.frames.length-1}" aria-label="Letter trace step">
      <button data-command="next" aria-label="Next step" aria-keyshortcuts="ArrowRight" title="Next step (→)">›</button></div>
    <div class="letter-body"></div>
    <p class="f-note">This pair illustrates the math, not processor cycles. The time above measures the whole list. A dot in the alignment marks a gap.</p></section>`;
}

function explain(l,i,j) {
  const {rows,cols,d}=l;
  const plus=Number(rows[i-1]!==cols[j-1]);
  return `<div class="trace-title">${rows.slice(0,i)} → ${cols.slice(0,j)} · cost ${d[i][j]}</div>
    <div class="cell-cost">${[[d[i-1][j],1,'↑ Delete'],[d[i][j-1],1,'← Insert'],[d[i-1][j-1],plus,plus?'↖ Replace':'↖ Keep']]
      .map(([n,k,name])=>`<span class="${n+k===d[i][j]?'best':''}">${name}<b>${n} + ${k} = ${n+k}</b></span>`).join('')}</div>`;
}

export function traceBody(l,f,cell) {
  const {rows,cols,d,numeric}=l;
  const m=rows.length, n=cols.length;
  const done=f.id[0]==='R';
  const [r,c]=cell||[-1,-1];
  const grid=range(m+1).map(i=>`<b class="${f.byte && f.hits[i-1]?'hit':''}">${rows[i-1]||'∅'}</b>`+
    range(n+1).map(j=>{
      const selected=i===r && j===c;
      const path=done && !cell && l.steps.find(s=>s.i===i && s.j===j);
      const equal=f.compare && f.hits[i-1] && j===f.j;
      const type=selected?'selected':cell && i>=r-1 && i<=r && j>=c-1 && j<=c?'parent':
        equal?'equal':
        path?path.a===path.b?'keep':'edit':j===f.j?'column':'';
      const visible=i===0 || j<f.j || (j===f.j && !f.compare);
      const val=visible?d[i][j]:equal?'•':'';
      if(!i || !j) return `<span class="border ${type}">${val}</span>`;
      return `<button data-cell="${i},${j}" aria-label="${rows.slice(0,i)} to ${cols.slice(0,j)}${visible?', distance '+val:''}" class="${type}">${val}</button>`;
    }).join('')).join('');
  const strip=(label,values,hit=false)=>`<div class="bit-row"><span>${label}</span>${values.map((v,i)=>
    `<b class="${hit && f.hits[i]?'hit':''}">${v}</b>`).join('')}</div>`;
  const live=f.hits?strip('Row',[...rows],!done)+(done?'':strip(numeric?'Equal?':'Matches',f.hits.map(Number),true))+
    (f.compare?'':numeric?strip('Score',range(m).map(k=>k+1+f.j-d[k+1][f.j])):
      strip('Change',f.deltas.map(x=>['−1','0','+1'][x+1]))):'';
  const edits=l.steps.filter(s=>s.a!==s.b).map(s=>{
    const [a,b]=l.transposed?[s.b,s.a]:[s.a,s.b];
    return a==='·'?'Insert '+b:b==='·'?'Delete '+a:a+' → '+b;
  }).join(' · ');
  return `${cell?explain(l,r,c):`<div class="trace-title">${f.title}</div><p>${f.text}</p>`}
    <div class="prefix-grid" style="--cols:${n+1}">
      <span></span><b>∅</b>${[...cols].map((x,i)=>`<button data-col="${i+1}" class="${f.byte && i+1===f.j?'reading':''}">${x}</button>`).join('')}${grid}</div>
    ${cell?'<p class="f-note">Choose the lowest cost. Ties give equally good ways to reach this cell.</p>':
      done?`<p class="edits"><b>One optimal alignment</b><br>${edits}</p>`:
      `<p class="f-note">${f.j?'Each cell is the edit distance between the prefixes ending at its row and column.':'∅ means an empty prefix. Its distance to any word is the length of that word.'}</p>`}
    ${live?`<div class="bits" style="--rows:${m}">${live}</div><p class="f-note">${f.compare?
      'A 1 marks an equal letter. It costs nothing to keep it on a diagonal move. The next step updates the distances.':numeric?
      (done?'':'The moving digits give the diagonal gain for each row: 2 for a match, 1 otherwise. ')+'C scores a cell as row + column − distance.':
      (done?'':'The moving bits follow row order: 1 means a match. ')+'Myers encodes how the distance changes from the cell above.'}</p>`:''}`;
}
