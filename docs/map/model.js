// A path describes one recorded pair in a concrete list. It is not a
// benchmark case or a selection of independently compilable algorithms.
export const machines = [
  {name:'Ryzen 9 9950X3D', gpu:'RTX 2000E Ada', ids:['ryzen-1','ryzen-16','ada'], cores:16, device:'ryzen'},
  {name:'Core i9-10980XE', gpu:'TITAN RTX', ids:['i9-1','i9-16','titan'], cores:16, device:'i9'},
  {name:'GB10 · Arm', gpu:'GB10 · Blackwell', ids:['gb10-1','gb10-20','spark'], cores:20, device:'gb10'},
];
export const targets = Object.fromEntries(machines.flatMap((m,host)=>m.ids.map((id,mode)=>{
  const gpu=mode===2, count=mode===1?m.cores:1;
  return [id,{id,mode,host,gpu,count,workers:count,name:gpu?m.gpu:m.name,
    device:gpu?(id==='spark'?'gb10-gpu':id):m.device, lanes:gpu?32:host===2?4:8}];
})));
export const levels={P:'Inputs',J:'Jobs',L:'Placement',U:'Sweep',R:'Result'};
export const labels={P1:'Classify',P2:'Pair domain',J1:'Ownership',J2:'Schedule',J3:'Workers',
  L1:'Scan shape',L2:'Orientation',L3:'Lane map',L4:'Range test',
  U1:'Masks',U2:'Myers step',U3:'Carry',U4:'Clipping',U5:'Panel seam',R1:'Distance',R2:'Output'};
export const examples={
  short:['Two short words','kitten × sitting'],
  cross:['Long × short','90 × 6 bytes'],
  column:['Two blocks','81 × 73 bytes'],
  tall:['Tall pair','350 × 340 bytes'],
  group:['Nine equal lengths','9 × 384 bytes'],
  panel:['Beyond one panel','1,026 × 1,025 bytes'],
  run:['Repeated byte','65 a’s × banana'],
  range:['Disjoint ranges','6 words · 75–324 bytes'],
};
export const shapes = {
  packed:'Short row',column:'Block columns',staged:'Two-stage pack',paired:'Paired columns',
  narrow:'Clipped columns',dynamic:'Runtime columns',wave:'Warp wavefront',
  panel:'Linked panels',run:'Run shortcut',disjoint:'Range shortcut'
};
export const modes=['Single core','Multicore','GPU'];
export const families={packed:'short',column:'columns',paired:'columns',narrow:'columns',dynamic:'columns',
  staged:'staged',wave:'staged',panel:'staged',run:'run',disjoint:'range'};

function word(length, seed, alphabet='abcdefghij') {
  let s='';
  for(let i=0;i<length;i++) {
    seed=(Math.imul(seed,1664525)+1013904223)>>>0;
    s+=alphabet[Math.floor(seed/2**32*alphabet.length)];
  }
  return s;
}

// Exact ASCII words fed to the probe. Their original indices survive sorting.
export function exampleList(key) {
  switch(key) {
    case 'short': return ['sitting','kitten'];
    case 'cross': return [word(90,123),'kitten'];
    case 'column': return [word(81,428),word(73,67)];
    case 'tall': return [word(350,12),word(340,505)];
    case 'group': return Array.from({length:9},(_,i)=>word(384,i*97+4));
    case 'panel': return [word(1026,81),word(1025,851)];
    case 'run': return ['a'.repeat(65),'banana'];
    case 'range': return [324,323,322,321,80,75].map((n,i)=>word(n,71+i,i<4?'ab':'xy'));
  }
  throw Error('Unknown example');
}

// Routes are labels for recorded work, not a second solver dispatch.
// E.g. a two-stage pack and two streams have the same input lengths on x86.
export function kindFor(r) {
  switch(r.route) {
    case 'run': return 'run';
    case 'range': return 'disjoint';
    case 'row': return 'packed';
    case 'columns': return r.placement.streams===2?'paired':!r.placement.blocks?'dynamic':
      r.sections.some(s=>s[6])?'narrow':'column';
    case 'staged': return r.placement.workers===1?'staged':r.sections.length>1?'panel':'wave';
    default: throw Error('Unknown captured route');
  }
}

const paths=new Map();
let captures;
export function setCaptures(data,sha256) {
  if(data.sourceSha256!==sha256) throw Error('Recorded solver does not match the measured source');
  for(const key of Object.keys(examples)) {
    const words=exampleList(key), n=words.length;
    if(JSON.stringify(data.examples[key])!==JSON.stringify(words)) throw Error('Stale example: '+key);
    for(const id of Object.keys(targets))
      if(data.targets[id]?.[key]?.pairs.length!==n*(n-1)/2) throw Error('Incomplete capture: '+id+'/'+key);
  }
  paths.clear();
  captures=data;
}

// Keep the original deep links: the range example opens on words 0 and 4.
export const defaultPair=key=>key==='range'?3:0;
function resolve(target,key,ordinal) {
  const {gpu,mode}=target, words=captures.examples[key], capture=captures.targets[target.id][key];
  const record=capture.pairs[ordinal], kind=kindFor(record), family=families[kind];
  const pattern=words[record.pattern], text=words[record.text];
  const [longer,shorter]=pattern.length>=text.length?[pattern,text]:[text,pattern];
  const run=kind==='run', skip=!record.placement, packed=kind==='packed';
  const rectangle=!gpu && !run && !packed && !record.circular;
  const warp=record.split, staged=kind==='staged', paired=kind==='paired';
  const panel=kind==='panel', clip=record.sections.some(s=>s[6]);
  const narrowSimd=capture.width===2, lanes=record.lanes, tick=record.schedule?.bytes;
  const rows=record.bits;
  const height=Math.ceil(pattern.length/64), pairs=capture.pairs.length;
  const steps=[];
  // key, display setting, source lines, explanation, hardware transfers.
  // Input/output signal directions are relative to the algorithm, never a
  // suggestion of measured hardware counters or literal register allocation.
  const add=(id,title,value,fn,lines,detail,signals,scope='Shared')=>{
    steps.push({id,title,value,fn,lines,detail,signals,scope});
  };
  const hostMemory=gpu?'host':'memory';
  const input=(part,label,detail)=>[part,'in',label,detail];
  const output=(part,label,detail)=>[part,'out',label,detail];
  const use=(part,label,detail)=>[part,'use',label,detail];
  const place=gpu?'GPU':'CPU';
  add('P1','Classify the words',words.length+' words · '+pairs+' pair'+(pairs===1?'':'s'),'solve',[1163,1186],
    'Read each byte length, mark words made of a single repeated byte, and keep the original index. '+
    (gpu?'The GPU build ranks all the words together.':'The CPU build separates runs before sorting the other words longest first.'),
    [input(hostMemory,'Input bytes','The host reads the caller’s NUL-terminated strings.'),
     output(hostMemory,'Word records','Length, index, pointer and a uniform flag travel together.')]);
  const domain=run&&!gpu?'Separate run jobs':longer.length<=64?'Short triangle':shorter.length<=64?'Long × short':'Long triangle';
  add('P2','Divide the pair triangle',domain,'PairDomain::split',[412,434],
    'Every unordered pair needs exactly one result. A cut at 64 bytes separates the long-word triangle, its cross rectangle and the short triangle. '+
    (run&&!gpu?'This run was set aside before the cut.':shorter.length<=64 && longer.length>64?
      (gpu?'The warp keeps this cross pair in the cooperative scan.':'Short strips extend across earlier long texts on the CPU.'):'This is a partition of the list, not a division of a word.'),
    [input(hostMemory,'Ranked lengths','The host finds the first word that fits in 64 bits.'),
     output(hostMemory,'Band limits','Two index intervals describe the domain without materializing every pair.')]);
  const ownership=()=>add('J1','Give the pair an owner',run&&!gpu?'Run × text':packed?'One short strip':rectangle?'Cross-group rectangle':domain==='Long × short'?'Rectangle rank':'Circular rank',
    packed?'Strip::before':!gpu&&(run||rectangle)?'packs::schedule':'PairRow',
    packed?[427,434]:run&&!gpu?[1071,1076]:rectangle?[1038,1045]:[371,411],
    run&&!gpu?'A run group owns matches against later words. The index check skips the diagonal and duplicates.':
    packed?'Each short pattern faces only earlier texts. The last pattern bounds the strip; finish discards pairs on or beyond its diagonal.':
    rectangle?'The two height groups meet in a rectangle, not in either group’s own triangle.':
    domain==='Long × short'?'A rank decodes to one long word and one short partner. The short triangle has its own strip jobs.':
    'Place partners around a circle. '+(key==='group'?'Nine words each own the next four partners: 9 × 4 = 36 pairs. ':'A rank names a pair within the current group. ')+
      (gpu?'Each block decodes one pair.':'A CPU tile can take several partners together.'),
    [input(gpu?'scheduler':'memory',gpu?'Block rank':'Pair range',gpu?'The grid supplies a block index, not word data.':'The ranked interval determines the next row or rectangle.'),
     use('registers','Index math','Integer arithmetic maps a rank to its owner and partner.')]);
  // On the GPU it is the running warp, not the scheduler, that decodes the pair.
  if(!gpu) ownership();
  add('J2',gpu?'Launch warp jobs':'Build the tile queue',gpu?'One warp per block':mode?'Bounded batches':'One worker',
    gpu?'warps::schedule':'packs::schedule',gpu?[1130,1159]:[987,1015],
    gpu?'The host packs words and padding, copies them to the device and launches a grid. Blocks decode ranks on the device; there is no uploaded list of pairs.':
      mode?'Limit work per tile so other workers can help. A full multi-block pack gets a '+(narrowSimd?'256':'384')+'-byte text budget on this team. Partial rectangles take one text.':
      'With one worker there is no need to split a full multi-block pack’s text batch. The same queue and tiles are used in OpenMP.',
    gpu?[input('host','Packed list','Host staging combines word descriptors, bytes and a warp of padding.'),
         output('memory','Device copy','The queue copies the packed list into device storage.'),
         use('scheduler','Launch grid','The grid distributes one-warp blocks, not individual bytes.')]:
        [output('memory','Tile descriptors','Each tile records ranked spans and a pattern window.'),
         use('scheduler','Work queue','The initial worker count is capped by the number of tiles.')],place);
  add('J3','Assign hardware workers',gpu?capture.threads+' threads per warp':capture.blocks+' CPU worker'+(capture.blocks===1?'':'s'),
    gpu?'warps::Jobs':'packs::Jobs',gpu?[1090,1117]:[971,986],
    gpu?'One block is one warp. Its index identifies either a cooperative pair or a short-pattern strip. The lanes then divide the work.':
    'Each worker starts at its own tile index, then claims the next available index with an atomic increment. This list has '+capture.tiles+' tile'+(capture.tiles===1?'':'s')+' for a team of '+target.workers+'.',
    [input('scheduler',gpu?'Block index':'Tile index',gpu?'Identify the work owned by this warp.':'Claim the next unprocessed tile, not a distance.'),
     use('cores',gpu?'Warp execution':'Worker team',gpu?'Streaming multiprocessors execute resident warps.':'Workers run tiles independently on the selected CPU.')],place);
  if(gpu) ownership();
  const shapeText={
    run:gpu?'The long word puts this pair in a cooperative job. One word repeats a byte, so this job counts instead. Two short GPU words would stay on the short-row path.':'The repeated word was separated on entry. Its zero-height tile counts matching bytes instead of building a matrix.',
    packed:gpu?'Both words fit in one 64-bit block. A warp shares one pattern and gives independent texts to different lanes.':'The shorter word fits in 64 bits. A first-fit pass packs patterns into slots, leaving two guard bits between neighbors. Longer partners can still be texts.',
    column:'These patterns need '+height+' blocks of 64 rows. Below six blocks, this example uses ordinary vertical columns with no pruning.',
    paired:'An odd group of nine equal lengths gives each owner four partners. Two adjacent owners fill one eight-lane pack. The unpaired text uses two stages instead. Select another cell in the distance triangle to compare them.',
    staged:'The pattern needs six 64-bit blocks. One text occupies this tile. Spare SIMD lanes compute a second stage for each pattern, two ticks behind the first.',
    narrow:'On GB10 the pack spans two 128-bit registers. Six-block patterns use clipped columns, not two local stages. Fixed sections advance two bytes per tick. An odd final byte uses a one-byte sweep.',
    dynamic:'The column exceeds the 16-block specialization limit. A variable-size vector holds the blocks. The same sweep advances them one byte at a time.',
    wave:'The pattern fits in one 32 × 32-row panel. Warp lanes cooperate on successive blocks of the same pair; no seam is allocated for it.',
    panel:'Even the shorter pattern needs 33 blocks. Process 1,024 rows, keep their bottom edge, then consume it while finishing the last row.',
    disjoint:'Four tall patterns form a full group. Two later texts fit in one batch. The byte ranges are disjoint, allowing a direct answer without a sweep.'
  };
  add('L1','Choose a scan shape',shapes[kind],gpu?'warps::Jobs':'Tile::scan',gpu?[1102,1126]:[872,913],shapeText[kind],
    [input('memory','Tile shape','Lengths and group sizes determine the eligible placement.'),
     use(gpu?'cores':'lanes',gpu?'Warp layout':'Pack layout','Placement chooses who holds each piece of work.')],place);
  if(!run) {
    add('L2','Orient the pair',pattern.length+' pattern × '+text.length+' text',gpu?'warps::Jobs':'packs::schedule',
      gpu?[1106,1121]:packed?[1047,1069]:[1022,1046],
      'The pattern gives the rows; each text byte advances a column. Exchanging them preserves the distance. '+
      (packed?'The short pattern meets an earlier text.':gpu?'Use the longer pattern if it fits a single panel; otherwise turn the pair around.':
       'The tile’s window supplies patterns. The owner supplies text. Orientation follows the group, not just the two lengths.'),
      [input('memory','Pattern + text','Word records point at the two byte ranges to compare.')],place);
    if(!skip) add('L3','Map logical positions',warp?record.positions.length+' active stages':packed&&gpu?'One pattern per warp':
      staged?record.placement.local_stages+' stages × '+lanes/record.placement.local_stages+' owners':
      paired?record.placement.streams+' texts × '+lanes/record.placement.streams+' owners':lanes+' logical lanes',
      'Stripe::Position',[494,558],
      warp?'A lane holds a single 32-bit block. Adjacent positions advance the same owner one tick apart. The last occupied stage determines the drain.':
      packed?(gpu?'Each lane owns one text at a time. A short strip uses 64-bit masks, not the 32-bit blocks of a cooperative warp.':
      'Within a 64-bit slot each pattern gets its own segment. Blank guards stop carries crossing between them. The same segment selects the result bits.'):
      staged?'A position names a stage and owner. This pair contributes from elements '+record.positions.join(' and ')+', one in each half of the pack.':
      paired?'Neighboring texts share an overlapping pattern window. Each half-pack holds an independent text stream. This is not a carry between lanes.':
      'An owner is one pattern column. Consecutive blocks stack vertically inside its lane. '+(narrowSimd?'Four logical lanes span two native vectors.':'One native vector can hold eight 64-bit values.'),
      [use('lanes',gpu?'Warp lanes':'SIMD slots','The position maps a logical owner, stream and stage to its executing lane.'),
       use('registers','Column state','The mapping keeps each owner’s live values together.')]);
    const vectorBuild=record.compare;
    if(record.hit) add('U1','Reuse the match masks','Retained group','Tile::scan',[877,901],
      'The same worker already built the table for this group. Shift the table view to the current pattern window. There is no new mask build for this tile.',
      [use('cache','Retained masks','The worker keeps the table from an earlier tile in this invocation.')],'CPU');
    else add('U1','Build the match masks',warp?'Two 16-row banks':vectorBuild?'Direct · SIMD compare':'Direct · set bits','MatchRows::build',[240,289],
      'Bit i is set when the pattern byte at row i matches the lookup byte. '+
      (warp?'One bank indexes the low nibble, another the high nibble. AND the two masks to recover exact matches using just 32 symbol rows.':
      'Address the table by byte, block and owner. '+(packed?'Row zero records the live pattern segments.':vectorBuild?
        'The text alphabet spans fewer than 64 byte values. A vector comparison fills each complete block; partial blocks insert individual bits.':
        'Set one bit per pattern byte. A pattern group can share its table across texts.')),
      [input('memory','Pattern bytes','Read the pattern slice for this panel or group.'),
       output('cache','Match masks',gpu?'Workers populate block-local shared scratch.':'The worker writes a reusable mask table in its scratch buffer.')]);
    // Building the table writes the scratch area. Reading one text byte
    // later in the sweep reverses that data flow; a range bypass never reads it.
    if(!skip) steps.at(-1).lookup={fn:'MatchRows::get',lines:[291,295],signals:[
      input('memory','Text byte','The current byte selects a row in the prepared table.'),
      input('cache',warp?'Two mask rows':'Mask row',warp?'Intersect the two half-byte masks.':'Read the row indexed by this byte, block and slot.')
    ]};
    if(kind==='disjoint') add('L4','Test the alphabet range','a–b versus x–y','Tile::scan',[904,912],
      'None of this text’s bytes lies between the smallest and largest byte in the pattern group. No match is possible. Overlapping ranges alone would not prove a match.',
      [input('memory','Text bytes','Test the text against the pattern group’s byte interval.'),use('cores','Range check','This shortcut runs on narrow CPU packs with a batch of texts.')],'CPU');
  }
  if(!skip) {
    add('U2','Advance a Myers column',rows+'-bit blocks · '+tick+' byte'+(tick>1?'s':'')+' per tick','Stripe::sweep',[630,671],
      'Look up each text byte, form the horizontal edge, then advance the column. Two bit sets encode vertical changes of +1 and −1; zeros in both mean no change. '+
      (tick>1?'Fixed sections advance '+tick+' bytes together. A one-byte sweep handles any remainder.':'The same update runs in every full scan.'),
      [input('cache','Match bits','Read the mask selected by byte, block and owner.'),
       use('lanes','Bit arithmetic','Addition propagates matches. Shifts and Boolean operations update rows in parallel.'),
       output('registers','Up / down','Keep the two vertical difference masks for the next column.')]);
    if(!packed) add('U3','Pass the edge',warp?'Shuffle · 1 tick':staged?'SIMD neighbor · 2 ticks':'Within a lane',
      warp||staged?'Stripe::forward':'Carry::last',warp||staged?[562,607]:[298,310],
      warp||staged?'Each owner needs the last horizontal difference from the preceding stage. '+(warp?'The warp shuffles it from a neighboring thread.':'A SIMD element supplies it through a two-tick queue.'):
      'The top bit of the last horizontal change becomes the input to the next block in this column. Other owners remain independent.',
      [input('registers','Edge bits','Two bits distinguish a positive, zero or negative difference.'),
       use('lanes',warp?'Shuffle':staged?'Element selection':'Block handoff','Only blocks of the same pattern share this edge.')]);
    if(panel) add('U5','Link successive panels','1,024 rows + 1 row','Stripe::staged',[716,746],
      'The last stage wraps to lane zero. Its outgoing edge is written behind the incoming reads. A distributed count of seam bits reconstructs the diagonal bound before storage is reused.',
      [output('memory','Seam bytes','Write one encoded horizontal difference per live column.'),
       input('memory','Incoming edge','The next panel consumes the saved edge.'),
       use('lanes','Warp reduction','All lanes need the same score bound to agree on the live interval.')]);
    if(clip) add('U4','Clip the frontier',panel?'Between panels':record.sections[0][3]+'-byte sections','Corridor',[86,115],
      'A known way to finish bounds the best possible cost. Keep only the rectangle that might still beat it. '+
      (panel?'Sample the outgoing seam where the remaining suffix lengths match.':'At a complete block near the diagonal, use the least gain across the pack. A padded lane may make this bound looser.'),
      [input('registers','Prefix gain','Use x + y − distance at a reachable boundary.'),
       use('lanes','Common bound','Every owner sharing a rectangle must be safe to clip.')]);
  }
  add('R1',run?'Count matching bytes':skip?'Use the longer length':'Recover the distance',
    run?'65 − 3 matches':skip?'No possible match':warp?'Sum lane contributions':'Popcount the live bits',
    run?'count_runs':skip?'Triangle::retain':'Stripe::score',run?[800,829]:skip?[148,160]:[673,695],
    run?'Three a’s can be retained in banana. Subtract the usable matches from the longer length. No bit-vector sweep is needed.':
    skip?'Substitute the common prefix length and insert or delete the rest. With no matches, this costs exactly the larger length.':
    'Start from the text length, then add the signed vertical changes over real pattern rows. '+
    (warp?'Reduce lane contributions across the warp.':staged?'Correct for padding using the horizontal edges still queued.':'Ignore padding and any unrelated segments.'),
    [input(run||skip?'memory':'registers',run?'Run byte':skip?'Lengths':'Signed changes',run?'Read the repeated byte and count its occurrences.':skip?'Only the two lengths matter here.':'Mask out unused rows before counting up minus down.'),
     use('lanes',warp?'Warp sum':skip?'Exact shortcut':'Bit count','Return one scalar distance for the pair.')]);
  add('R2','Restore input order','out['+ordinal+'] = '+record.distance,'Triangle::put',[147,160],
    'Sort the two original indices, not the words. A triangular index gives each pair a unique destination. '+
    (gpu?'The GPU writes mapped scores. After the queue finishes, the host copies them into the caller’s array.':'Workers write disjoint slots of the caller’s result array.'),
    [output(gpu?'host':'memory','Distance','Store the exact distance in the original pair order.')]);
  // The actual first instantiation; later sections can change height or pace.
  const overrides=(values,defaults)=>Object.fromEntries(Object.entries(values)
    .filter(([k,v])=>v!==defaults[k]));
  const stripe=skip?null:{
    placement:overrides(record.placement,{blocks:1,slots:0,streams:1,local_stages:1,workers:1}),
    schedule:overrides(record.schedule,{bytes:1,delay:0,unroll:1})
  };
  const pairLabel=[record.pattern,record.text].sort((a,b)=>a-b).join(' × ');
  return {target,key,kind,family,words,sample:{pattern,text},steps,pairs,skip,clip,stripe,capture,record,ordinal,pairLabel};
}

// The dispatch site and the implementation it reaches are often separate.
export function sourceSections(path,s) {
  const sections=[s], add=(fn,first,last)=>sections.push({fn,lines:[first,last]});
  switch(s.id) {
    case 'P1': add('distances',1201,1223);break;
    case 'P2': add('solve',1180,1197);break;
    case 'J2': if(!path.target.gpu) add('Queue order',1071,1084);break;
    case 'L1':
      if(path.family==='short') add('short_row',778,797);
      if(path.family==='staged') add('Stripe::staged',696,747);
      if(path.family==='columns') add('Tile::columns',915,967);
      if(path.kind==='run') add('count_runs',809,829);
      if(path.stripe) add('Placement & Schedule',435,452);
      break;
    case 'L3': add('Placement & Schedule',435,452);add('Group',193,201);break;
    case 'U1':
      if(s.lookup) sections.push(s.lookup);
      if(!path.record.hit) add('distribute · makeIdxMap',172,178);
      add('MatchRows::scratch',204,229);break;
    case 'U2': add('Column::edge & advance',312,330);add('Stripe::clock',608,624);break;
    case 'U4': add('Frontier::walk',68,86);
      if(path.target.gpu) add('Panel bound',709,746);
      else add('Section bound',919,950);
      break;
    case 'R1': if(!path.skip) {
      if(path.family==='staged') add('Panel score',733,745);
      else add('Stripe::finish',749,761);
    } break;
    case 'R2': if(path.target.gpu) add('Copy scores',1143,1160);break;
  }
  return sections;
}

// Inverse navigation: a dimmed socket is a request for a valid example,
// never permission to turn off a required caller. Prefer the current host.
const ranked=new WeakMap();
export function rankedPaths(path) {
  if(ranked.has(path)) return ranked.get(path);
  const {target:t,key}=path;
  const rank=p=> (p.key!==key?5:p.ordinal!==path.ordinal?2:0)+(p.target.host!==t.host?4:0)+
    (p.target.mode===t.mode?0:p.target.gpu===t.gpu?1:3);
  const matches=[];
  for(const target of Object.values(targets)) for(const k of Object.keys(examples)) {
    if(k===key) {
      for(let pair=0;pair<path.pairs;pair++) matches.push(getPath(target,k,pair));
    } else matches.push(getPath(target,k));
  }
  ranked.set(path,matches.sort((a,b)=>rank(a)-rank(b)));
  return matches;
}
export const findPath=(path,test)=>rankedPaths(path).find(test);
export function getPath(target,key,ordinal=defaultPair(key)) {
  if(!Number.isInteger(ordinal) || !captures.targets[target.id][key].pairs[ordinal]) ordinal=defaultPair(key);
  const id=target.id+':'+key+':'+ordinal;
  if(!paths.has(id)) paths.set(id,resolve(target,key,ordinal));
  return paths.get(id);
}
