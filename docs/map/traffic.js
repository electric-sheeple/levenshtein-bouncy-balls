import {partName} from './diagram.js';

export const ink={in:'#62eaff',out:'#ffbf72',use:'#c4a4ff',choice:'#a6bad7',skip:'#46f3cf'};
export const ends=e=>e.from+(e.kind==='use'?' uses ':e.kind==='choice'?' constrains ':' → ')+e.to;
export const flowChip=e=>'<button class="flow-item '+e.kind+'" data-flow="'+e.key+'"><span>'+ends(e)+'</span><b>'+e.label+'</b></button>';

// The map traces decisions. In the chamber the links instead name actual
// dependencies; not every neighboring pair of decisions exchanges data.
export function traffic(path) {
  const edges=[],hardware={},index={};
  const link=(from,to,label,detail,kind='data')=>{
    const e={from,to,id:to,key:from+'-'+to,kind,label,detail};
    index[e.key]=e;edges.push(e);
  };
  for(const s of path.steps) {
    hardware[s.id]=s.signals.concat(s.lookup?.signals||[]).map(([part,kind,label,detail],i)=>{
      const name=partName(part,path.target.gpu);
      const e={id:s.id,part,kind,label,detail,key:s.id+'-'+part+i,lookup:i>=s.signals.length,
        from:kind==='in'?name:s.id,to:kind==='in'?s.id:name};
      index[e.key]=e;
      return e;
    });
  }
  link('Words','P1','Input list','The caller supplies NUL-terminated byte strings.');
  link('P1','P2','Ranked records','Lengths and uniform flags determine the domains.');
  link('P2','J2','Band limits','Each scheduler receives the same pair-domain description.');
  if(path.target.gpu) {
    link('J2','J3','Grid shape','One block is one warp.');
    link('J3','J1','Block rank','The warp decodes a block rank into a pair or strip.');
    link('J1','L1','Pair or strip','A rank in the short triangle selects a strip. Other ranks select cooperative pairs.');
  } else {
    link('P2','J1','Ranked bands','The scheduler groups long patterns, short strips and runs.');
    link('J1','J2','Pattern window','A group and a range of partner texts describe a tile.');
    link('J2','J3','Tile queue','Workers take queued tiles rather than a precomputed list of distances.');
    link('J3','L1','Tile','The worker decodes the tile height, slots and text count.');
  }
  if(path.kind==='run') link('L1','R1','Run shortcut','A repeated byte and both lengths suffice to count usable matches.','skip');
  else {
    link('L1','L2','Shape','The execution branch constrains how the two words can be oriented.','choice');
    if(path.record.hit) link('L2','U1','Pattern window','Reuse the matching window of the retained table.');
    else link('L2','U1','Pattern bytes','Build a match table from the pattern.');
    if(path.kind==='disjoint') {
      link('L2','L4','Text bytes','Test all the text bytes against this pattern group’s range.');
      link('L4','R1','Disjoint ranges','No match is possible, so the distance is the longer length.','skip');
    } else {
      link('L1','L3','Placement','The selected shape binds streams, owners and stages.','choice');
      link('L3','U2','Coordinates','Logical positions select the mask block and owner.');
      link('L2','U2','Text stream','Successive text bytes drive the column cursor.');
      link('U1','U2','Match bits','The selected mask marks pattern positions matching this byte.');
      if(hardware.U3) link('U2','U3','Horizontal edge','The last two difference bits feed the next block or stage.');
      if(path.clip) link('U4','U2','Live interval','A bounded rectangle constrains the following sweep.','choice');
      if(hardware.U5) {
        link('U3','U5','Boundary bits','The last stage wraps its horizontal difference back to lane zero.');
        link('U5','U4','Suffix gain','Counting the set bits after the probe reconstructs the diagonal bound.');
      } else if(path.clip) link('U2','U4','Vertical differences','Measure gain at complete block boundaries before starting the next section.');
      link('U2','R1','Final column','The score uses the signed sum of differences on real pattern rows.');
    }
  }
  link('R1','R2','Distance','Write one exact result at the pair’s original triangular index.');
  return {edges,hardware,index};
}
