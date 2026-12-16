// The stage and the board share a perspective camera. Canvas draws the wiring;
// the projected controls are real buttons for touch, focus and keyboard input.
import {drawBoard} from './board.js';
import {ends,ink} from './traffic.js';
import {partName} from './diagram.js';

export const colors = {P:'#46f3cf', J:'#62bcff', L:'#be98ff', U:'#ffb15e', R:'#ff7ba0'};
const clamp = (x,lo,hi) => Math.min(hi,Math.max(lo,x));
const tau = Math.PI * 2;
const home = {yaw:.22, pitch:.40, x:0, y:4.38, z:0, zoom:1, panX:0, panY:0};
const labels = {
  P1:'Runs', P2:'Disjoint sets', P3:'Orientation',
  J1:'Ownership', J2:'Split jobs', J3:'Rectangles', J4:'Schedule', J5:'Claim size', J6:'Placement', J7:'GPU index',
  L1:'Packing', L2:'Texts', L3:'Stripes', L4:'Wavefront', L5:'Overlap', L6:'Pairs / vector', L7:'Pairs / block',
  U1:'State', U2:'Block size', U3:'Masks', U4:'Build masks', U5:'Feed lanes', U6:'Skip blocks', U7:'Tile shape', U8:'Panels',
  R1:'Distance', R2:'Output slots',
};

// The twists keep neighboring switches at different depths. The flanks of
// the tangle carry shortcut results straight to their destination.
const layers = [
  ['P2','P1','P3'], ['J2','J1','J4','J3','J7','J6','J5'],
  ['L5','L2','L4','L3','L7','L1','L6'], ['U6','U8','U3','U7','U1','U4','U2','U5'], ['R1','R2']
];
const space = {}, ordered = {};
const levelY=i=>7.48-i*1.235;
// Back and front banks are conceptual neighborhoods, not a time axis.
// Keep their sockets stable across targets so the route, not the board, moves.
const banks=[
  [['P1','P3'],['P2']],                      // test / orient and additional shortcuts
  [['J1','J2','J3','J7'],['J4','J5','J6']],  // work mapping / scheduling
  [['L1','L2','L3','L6'],['L4','L5','L7']],  // independent work / cooperating lanes
  [['U1','U2','U7','U8'],['U6','U3','U4','U5']], // state & shape / feeding the scan
  [['R1'],['R2']]
];
banks.forEach((rows,i)=>rows.forEach((row,front)=>row.forEach((id,j)=>{
  const slots={
    1:[i===4 ? (front?2.45:-1.35) : .42],
    2:[-2.22,3.5], 3:[-2.2,.6,3.35],
    4:front?[-2.34,.2,2.77,5.25]:[-3.88,-1.2,1.52,4.3]
  };
  ordered[id]=[slots[row.length][j],levelY(i),front ? .8 : -.8];
})));
layers.forEach((row,i) => row.forEach((id,j) => {
  const t = 2*j/(row.length-1)-1;
  const x = t * [2.8,4.7,5.25,4.98,1.55][i];
  const z = .72*Math.sin(t*4.4+i*2.7) - x*.18;
  space[id] = [x, 7.57-i*1.22 + .085*Math.cos(j*2.8+i*1.42), z];
}));
const blend=(a,b,t)=>a+(b-a)*t;
function position(id,t) {
  return space[id].map((n,i)=>blend(n,ordered[id][i],t));
}

function camera(view,w,h) {
  const {yaw,pitch,zoom} = view;
  const sin = Math.sin(yaw), cos = Math.cos(yaw), up = Math.sin(pitch), forward = Math.cos(pitch);
  const sx = Math.min(w/14.3,h/8.2)*zoom, sy = Math.min(h/12.3,w/7.6)*zoom;
  function project(x,y,z) {
    x -= view.x; y -= view.y; z -= view.z;
    const r = x*sin+z*cos, depth = r*forward+y*up;
    const s = 23/Math.max(3,23-depth);
    return {x:w*(.5+view.panX)+(x*cos-z*sin)*sx*s, y:h*(.45+view.panY)+(r*up-y*forward)*sy*s, s};
  }
  return {project,sx,sy};
}

function line(ctx,a,b,color,width) {
  ctx.beginPath(); ctx.moveTo(a.x,a.y); ctx.lineTo(b.x,b.y);
  ctx.strokeStyle=color; ctx.lineWidth=width; ctx.stroke();
}
function glow(ctx,x,y,r,color) {
  const gradient = ctx.createRadialGradient(x,y,0,x,y,r);
  gradient.addColorStop(0,color); gradient.addColorStop(1,color.slice(0,7)+'00');
  ctx.fillStyle=gradient; ctx.fillRect(x-r,y-r,2*r,2*r);
}
function atmosphere(ctx,w,h,project) {
  ctx.fillStyle='#070e20';ctx.fillRect(0,0,w,h);
  glow(ctx,w*.47,h*.35,h*.66,'#26357765');
  glow(ctx,w*.45,h*.82,h*.38,'#0e698944');
  // Deterministic dust, so camera motion never makes the sky flicker.
  for(let i=1;i<360;i++) {
    const x=(Math.sin(i*179)*.5+.5)*w, y=(i*.618034%1)*h;
    ctx.fillStyle=i%5?'#b5dbff38':'#a0dcff73';
    ctx.fillRect(x,y,i%7?1:1.75,i%7?1:1.75);
  }
  ctx.save();
  const floor = ctx.createLinearGradient(0,h*.48,0,h);
  floor.addColorStop(0,'#4687ac00');floor.addColorStop(.8,'#4687ac64');floor.addColorStop(1,'#4687ac30');
  for(let i=-16;i<=16;i++) {
    line(ctx,project(i,-.31,-14),project(i,-.31,9),floor,.65);
    line(ctx,project(-16,-.31,i*.7),project(16,-.31,i*.7),floor,.65);
  }
  ctx.restore();
}

// A chamfered sheet for each group of decisions. Draw the planes in
// world space with the board's camera so they stay parallel through an orbit.
function planes(ctx,project,model,labels,mix,place,regions,width) {
  const focus=model.beat?.id[0] || (model.group?model.level:model.preview[0]);
  for(let i=layers.length-1;i>=0;i--) {
    const row=layers[i], k=row[0][0], y=levelY(i)-.12;
    const tone=colors[k];
    const bright=model.hover && !model.beat ? model.clients.some(id=>id[0]===k) : focus===k;
    const label=labels[k];
    label.hidden=!mix;
    if(!mix) continue;
    place(label,project(width<500?-5.75:-5.34,y,0));
    label.style.opacity=mix;
    label.classList.toggle('lit',bright);
    label.setAttribute('aria-pressed',String(k===model.level));
    const at=(x,z)=>project(x,y,z);
    const hull=[[-6.22,-1.08],[-5.94,-1.41],[5.82,-1.41],[6.1,-1.08],
      [6.1,1.08],[5.82,1.41],[-5.94,1.41],[-6.22,1.08]].map(([x,z])=>at(x,z));
    ctx.save();
    ctx.globalAlpha=mix;
    const glass=ctx.createLinearGradient(hull[0].x,hull[0].y,hull[3].x,hull[3].y);
    glass.addColorStop(0,tone+(bright?'52':'2e'));
    glass.addColorStop(.24,tone+(bright?'24':'12'));
    glass.addColorStop(.82,tone+(bright?'31':'19'));
    glass.addColorStop(1,tone+(bright?'48':'29'));
    const face=new Path2D();
    for(const p of hull) face.lineTo(p.x,p.y);
    face.closePath();
    if(mix>.5) regions.push({level:k,face});
    ctx.fillStyle=glass; ctx.fill(face);
    ctx.strokeStyle=tone+(bright?'b8':'68');ctx.lineWidth=1;ctx.stroke(face);
    line(ctx,at(-4.53,-1.4),at(-4.53,1.4),tone+'55',1);
    for(let x=-4;x<5.9;x+=.5) line(ctx,at(x,-1.4),at(x,1.4),tone+'15',.7);
    line(ctx,at(-4.53,0),at(6.08,0),tone+'39',.85);
    line(ctx,hull[6],hull[5],tone+(bright?'ee':'80'),bright?1.7:1);
    line(ctx,project(-5.94,y-.07,1.41),project(5.82,y-.07,1.41),tone+'50',.8);
    for(const id of row) {
      const [x,,z]=ordered[id];
      ctx.beginPath();
      for(let j=0;j<=32;j++) {
        const p=at(x+.46*Math.cos(j*tau/32),z+.46*Math.sin(j*tau/32));
        ctx.lineTo(p.x,p.y);
      }
      ctx.strokeStyle=tone+(model.active.has(id)?'a0':'35');ctx.lineWidth=1.35;ctx.stroke();
    }
    ctx.restore();
  }
}

function curve(a,b,c,d) {
  return t => {
    const u=1-t, v=u*u*u, w=3*u*u*t, x=3*u*t*t, y=t*t*t;
    return {x:v*a.x+w*b.x+x*c.x+y*d.x, y:v*a.y+w*b.y+x*c.y+y*d.y};
  };
}

// A moving pulse is reserved for an actual value. A dashed tether describes
// where an operation executes or which choice constrains another decision.
function filament(ctx,hit,e,path,color,strong,active,time,alpha) {
  const [a,b,c,d]=path;
  const stroke=new Path2D();
  stroke.moveTo(a.x,a.y);stroke.bezierCurveTo(b.x,b.y,c.x,c.y,d.x,d.y);
  if(e.key) hit.push({stroke,e,path});
  const data=e.kind!=='use' && e.kind!=='choice';
  const point=curve(...path);
  ctx.save();
  ctx.globalAlpha=alpha;
  if(strong) {
    ctx.strokeStyle=color+'20';ctx.lineWidth=e.part?9:5;ctx.stroke(stroke);
  }
  ctx.strokeStyle=color;ctx.lineWidth=strong?2.1:1.15;
  if(!data) ctx.setLineDash(e.part?[5,4]:[3,4]);
  ctx.stroke(stroke);
  if(data && strong) {
    for(const t of e.part?[.26,.78]:[.6]) {
      const p=point(t), q=point(t-.025);
      ctx.save();ctx.translate(p.x,p.y);ctx.rotate(Math.atan2(p.y-q.y,p.x-q.x));
      ctx.beginPath();ctx.moveTo(5,0);ctx.lineTo(-5,-4);ctx.lineTo(-3,0);ctx.lineTo(-5,4);
      ctx.closePath();ctx.fillStyle=color;ctx.fill();ctx.restore();
    }
  }
  if(data && active) {
    const p=point(time%1);
    glow(ctx,p.x,p.y,strong?13:6,color+'de');
    ctx.beginPath();ctx.arc(p.x,p.y,strong?2.7:1.7,0,tau);
    ctx.fillStyle=strong?'white':color;ctx.fill();
  }
  ctx.restore();
}

function hardwarePath(e,point,pin,sx,i,bow=0) {
  const [a,d]=e.kind==='in'?[pin,point]:[point,pin];
  const dx=d.x-a.x,dy=d.y-a.y, bend=(i%2?1:-1)*sx*.58;
  // Bend sideways only. A source below its destination must never appear to
  // send the value down into another chip or above the receiving plane.
  return [a,{x:a.x+dx*.13+bend+bow*sx,y:a.y+dy*.45},
    {x:d.x-dx*.09-bend+bow*sx,y:d.y-dy*.45},d];
}

function wires(ctx,points,model,origin,time,{project,sx,sy},mix,anchors,hit,focus,bends) {
  hit.length=0;
  const current=model.preview;
  const f=model.beat;
  for(const [i,e] of model.edges.entries()) {
    const {from,to,kind}=e, a=from==='Words'?origin:points[from], d=points[to];
    const related=model.group?from[0]===model.level || to[0]===model.level:
      !model.hover && (from===current || to===current);
    // A cached job needs no planner inputs. The short sample also has no
    // shortcut or saved carries; C still needs its bottom edge at R1.
    const live=f ? to===f.id && !f.reusePlan && kind!=='skip' && from!=='U6' && !(from==='U8' && to==='U1') : related;
    const bright=focus ? e.key===focus : live;
    const power=bright ? 1 : (focus || f || model.hover) ? .16 : kind==='choice' ? .34 : .53;
    const segment=(path,alpha=1,shift=0)=>filament(ctx,hit,e,path,ink[kind]||colors[from==='Words'?'P':from[0]],
      bright,bright && (!f || live),time*.48+i*.641+shift,power*alpha);
    const dx=d.x-a.x,dy=d.y-a.y;
    if(from==='Words') {
      segment([a,{x:a.x,y:a.y+sy*.54},{x:d.x,y:d.y-sy*.66},d]);
    } else if(kind==='skip') {
      // Draw the bypass outside the stack, away from unused sockets.
      if(mix) {
        const x=from==='P1'?6.36:6.23;
        const upper=project(x,levelY(0)-.5,0), lower=project(x,levelY(4)+.48,0);
        segment([a,{x:a.x+sx,y:a.y+sy*.57},{x:upper.x,y:upper.y-sy*.67},upper],mix);
        segment([upper,upper,lower,lower],mix,.33);
        segment([lower,{x:lower.x,y:lower.y+sy*.65},{x:d.x+sx,y:d.y},d],mix,.66);
      }
      if(mix<1) {
        const x=origin.x+(from==='P1'?1:-1)*sx*7.7;
        segment([a,{x,y:a.y+dy*.10},{x,y:d.y-dy*.04},d],1-mix);
      }
    } else if(from[0]===to[0]) {
      // Route long spans through the gap between banks instead of arching
      // into the deck above (e.g. the J1 → J7 wave table behind P2).
      const bank=ordered[from][2]===ordered[to][2]?ordered[from][2]:0;
      const bend=blend(i%2 ? .42 : -.42,bank?-.35*bank:-.45,mix)*sy*clamp(Math.abs(dx)/sx*.47,.7,1.65);
      segment([a,{x:a.x+dx*.27,y:a.y+bend},{x:d.x-dx*.25,y:d.y+bend},d]);
    } else {
      const bend=Math.sin(i*234)*sx*.52*(1-mix);
      segment([a,{x:a.x+bend,y:a.y+dy*.64},{x:d.x-bend,y:d.y-dy*.54},d]);
    }
  }
  for(const [i,e] of model.flows.entries()) {
    const pin=project(...anchors[e.part]);
    const path=hardwarePath(e,points[e.id],pin,sx,i,bends[i]);
    const bright=!focus || e.key===focus;
    filament(ctx,hit,e,path,ink[e.kind],bright,bright,time*.47+i*.3,bright?1:.21);
    if(!bright) continue;
    glow(ctx,pin.x,pin.y,Math.min(sx*.5,36),ink[e.kind]+'90');
    ctx.beginPath();ctx.ellipse(pin.x,pin.y,11,4,0,0,tau);
    ctx.strokeStyle=ink[e.kind];ctx.lineWidth=1.5;ctx.stroke();
  }
}

// Resolve projected label collisions in screen space, without changing the
// order of edges or mutating the model when a camera move lines up two nodes.
function positions(project,radius,mix) {
  const points=Object.fromEntries(Object.keys(space).map(id=>[id,project(...position(id,mix))]));
  const all=Object.values(points);
  for(let k=0;k<6;k++) for(let i=0;i<all.length;i++) for(let j=0;j<i;j++) {
    const a=all[i], b=all[j], dx=a.x-b.x,dy=a.y-b.y;
    const len=Math.hypot(dx,dy)||.1;
    if(len>=radius) continue;
    const push=(radius-len)*.51/len;
    a.x+=dx*push; b.x-=dx*push; a.y+=dy*push; b.y-=dy*push;
  }
  return points;
}

export function createSky(box,actions) {
  const canvas=box.querySelector('canvas'), ctx=canvas.getContext('2d');
  const backdrop=document.createElement('canvas'), bg=backdrop.getContext('2d');
  const problem=box.querySelector('.problem');
  const labelsByLevel=Object.fromEntries([...box.querySelectorAll('.plane-label')].map(el=>[el.dataset.level,el]));
  const nodes={}, chips={}, regions=[];
  const token=document.createElement('span');
  token.className='flight-token';
  token.setAttribute('aria-hidden','true');
  box.append(token);
  let origin, letter, started, overLink, emphasis;
  const hit=[], tags=[], bends=[];
  let view={...home}, goal={...home}, model, frame, last=0, time=0, travel=7;
  let width=0, height=0, resize=true, baseDirty=true, anchors={}, lens, layout, drag;
  const reduce=matchMedia('(prefers-reduced-motion: reduce)');
  let motion=!reduce.matches;
  let flat=1, transition=1, mix=1;
  function schedule() {
    if(!frame && !document.hidden) frame=requestAnimationFrame(draw);
  }
  function resizeView() {
    const ratio=Math.min(2,window.devicePixelRatio || 1);
    width=box.clientWidth; height=box.clientHeight;
    for(const c of [canvas,backdrop]) {
      c.width=Math.round(width*ratio); c.height=Math.round(height*ratio);
      c.getContext('2d').setTransform(ratio,0,0,ratio,0,0);
    }
    resize=false; baseDirty=true;
  }
  function place(el,p) {el.style.transform='translate('+p.x+'px,'+p.y+'px) translate(-50%,-50%)'}
  function button(cls,id,kind) {
    const el=document.createElement('button');
    el.className=cls;el.dataset[kind]=id;
    box.append(el);
    return el;
  }
  for(const id of Object.keys(labels)) {
    const el=button('orb',id,'node'); nodes[id]=el;
    el.style.setProperty('--tone',colors[id[0]]);
    el.innerHTML='<span>'+id+'</span><small>'+labels[id]+'</small>';
  }
  // Find clear sections of the actual wire, rather than covering another
  // switch with a floating label. The strip below remains legible at any zoom.
  function annotate() {
    const show=width>=630 && model.flows.length<=3;
    tags.forEach(el=>el.hidden=true);
    bends.length=0;
    if(!show || !model.flows.length) return;
    const parent=box.getBoundingClientRect();
    const avoid=[...box.querySelectorAll('.orb span,.orb small,.chip-pin:not([hidden]),.plane-label,.problem')].flatMap(el=>{
      const r=el.getBoundingClientRect();
      return r.width?[{x:r.left-parent.left+r.width/2,y:r.top-parent.top+r.height/2,w:r.width/2,h:r.height/2}]:[];
    });
    for(const p of Object.values(anchors)) avoid.push({...lens.project(...p),w:16,h:9});
    model.flows.forEach((e,i)=>{
      const el=tags[i] ||= button('cargo',e.key,'flow');
      el.dataset.flow=e.key;
      el.textContent=({in:'↑ ',out:'↓ ',use:'◇ '})[e.kind]+e.label;
      el.setAttribute('aria-label',ends(e)+' · '+e.label);
      el.style.setProperty('--signal',ink[e.kind]);
      el.title=e.detail;
      el.hidden=false;
      const w=el.offsetWidth/2+3,h=el.offsetHeight/2+2;
      const pin=lens.project(...anchors[e.part]);
      // Prefer a small bend, but don't route through an unrelated socket:
      // that can make an input look as though it feeds a different decision.
      let best=Infinity, label;
      for(const bow of [0,.8,-.8,1.6,-1.6,2.4,-2.4,3.2,-3.2]) {
        const at=curve(...hardwarePath(e,layout[e.id],pin,lens.sx,i,bow));
        let score=Math.abs(bow), spot;
        for(let j=2;j<=18;j++) {
          const ratio=j/20, p=at(e.kind==='in'?ratio:1-ratio);
          if(p.x<5 || p.x>width-5 || p.y<10 || p.y>height-5) score+=5;
          let room=ratio>=.15 && (!spot || ratio<.3) && p.x>w && p.x<width-w && p.y>78 && p.y<height-h;
          for(const q of avoid) {
            const dx=Math.abs(p.x-q.x)-q.w, dy=Math.abs(p.y-q.y)-q.h;
            if(dx<2 && dy<2) score+=2;
            if(dx<w && dy<h) room=false;
          }
          if(room) spot=p;
        }
        if(!spot) score+=12;
        if(score<best) {best=score;label=spot;bends[i]=bow}
      }
      if(label) {place(el,label);avoid.push({...label,w,h})}
      else el.hidden=true;
    });
  }
  function paintBase() {
    lens=camera(view,width,height);
    const {project,sx,sy}=lens;
    atmosphere(bg,width,height,project);
    regions.length=0;
    anchors=drawBoard(bg,project,{...model.target,active:model.parts,hover:model.hover,scale:sx,regions});
    for(const id of Object.keys(chips)) chips[id].hidden=!(id in anchors);
    for(const [id,p] of Object.entries(anchors)) {
      const el=chips[id] ||= button('chip-pin',id,'chip');
      const hot=model.parts.has(id);
      el.hidden=false;
      el.classList.toggle('hot',hot);
      const signal=model.flows.find(e=>e.part===id);
      el.style.setProperty('--signal',signal?ink[signal.kind]:'var(--cyan)');
      el.setAttribute('aria-pressed',String(model.hover===id));
      el.textContent=partName(id,model.target.gpu);
      el.setAttribute('aria-label','Inspect '+el.textContent);
      const screen=project(...p);
      // On the two cards the host straddles both rows. Keep its long label
      // between its neighbors even when the camera swings past the bracket.
      if(id==='host' && model.target.device!=='gb10-gpu') {
        const [back,front]=model.target.device==='ada'?['scheduler','cache']:['registers','lanes'];
        const lo=project(...anchors[back]).y, hi=project(...anchors[front]).y;
        const gap=Math.min((hi-lo)/2,el.offsetHeight+2);
        screen.y=clamp(screen.y,lo+gap,hi-gap);
      }
      place(el,{x:screen.x,y:screen.y+Math.min(14,sy*.23)});
    }
    planes(bg,project,model,labelsByLevel,mix,place,regions,width);
    const radius=clamp(Math.min(sx,sy)*1.12,width<=620?35:48,61);
    layout=positions(project,blend(radius,width<=620?29:40,mix),mix);
    const compact=mix>.5 && height<600;
    box.classList.toggle('compact-planes',compact);
    const showNames=width>650 && (compact || height>510) && Math.abs(view.yaw)<.61;
    for(const [id,p] of Object.entries(layout)) {
      const el=nodes[id];
      place(el,p);
      // Suppress a secondary label rather than painting over another switch.
      const gap=compact?43:56;
      const clear=!Object.values(layout).some(q =>
        q!==p && q.y>p.y+2 && q.y<p.y+gap && Math.abs(q.x-p.x)<56);
      el.classList.toggle('named',showNames && clear);
      el.classList.toggle('crowded',mix>.5 && (!clear || width<=650));
    }
    // Anchor the input to the viewport, including during close inspection.
    // The tangle and board still use a single shared perspective camera.
    origin={x:width/2,y:clamp(height*.065,29,60)};
    place(problem,origin);
    const cursor=problem.querySelector('.reading');
    if(cursor) {
      const r=cursor.getBoundingClientRect(), parent=box.getBoundingClientRect();
      letter={x:r.left+r.width/2-parent.left,y:r.bottom-parent.top};
    }
    annotate();
    baseDirty=false;
  }
  function draw(now) {
    frame=0;
    if(!model || document.hidden) return;
    if(resize) resizeView();
    if(!width || !height) return;
    const dt=Math.min(.06,(now-last)/1000);
    last=now;
    let moving=false;
    if(transition!==flat) {
      transition=reduce.matches || !motion?flat:clamp(transition+(flat?dt:-dt)*1.7,0,1);
      mix=transition*transition*(3-2*transition);
      baseDirty=true;moving=transition!==flat;
    }
    for(const k of Object.keys(goal)) {
      if(view[k]===goal[k]) continue;
      const diff=goal[k]-view[k];
      if(reduce.matches || Math.abs(diff)<.001) view[k]=goal[k];
      else {view[k]+=diff*(1-Math.exp(-dt*travel)); moving=true}
      baseDirty=true;
    }
    if(baseDirty) paintBase();
    const {project,sx,sy}=lens;
    if(motion) time+=dt;
    const points={};
    for(const [id,p] of Object.entries(layout)) {
      // Bob around the projected equilibrium without moving a pointer target.
      const el=nodes[id], phase=.86*time+space[id][0]*.47+space[id][1]*.6;
      const offset=(1-mix)*Math.min(sy*.04,2.4)*Math.sin(phase);
      points[id]={x:p.x,y:p.y+offset};
      el.firstElementChild.style.transform='translateY('+offset+'px)';
    }
    ctx.drawImage(backdrop,0,0,width,height);
    const focus=overLink?.key || emphasis || model.selectedLink;
    wires(ctx,points,model,{x:origin.x,y:origin.y+20},time,lens,mix,anchors,hit,focus,bends);
    tags.forEach(el=>el.style.opacity=focus && el.dataset.flow!==focus ? .38 : 1);
    if(!token.hidden) {
      // Show the actual comparison, mask/gains or output, never a letter
      // flying into the first arbitrary resource associated with a decision.
      const f=model.beat, start=points[f.id];
      const t=motion && model.playing?clamp((now-started)/f.duration,0,1):.5;
      const link=f.id==='U1'?hit.find(r=>r.e.from===model.feed && r.e.to==='U1'):
        f.id==='R2'?hit.find(r=>r.e.part==='memory' && r.e.kind==='out'):null;
      const p=link?curve(...link.path)(t):f.compare?curve(letter,letter,start,start)(t):start;
      place(token,{x:p.x,y:p.y-20});
    }
    if(moving || motion) schedule();
  }

  // Translation is in viewport units, so a resize preserves the composition.
  function pan(x,y) {
    goal.panX=clamp(x,-1.5,1.5);
    goal.panY=clamp(y,-1.5,1.5);
    schedule();
  }
  function partAt(e) {
    if(e.target!==box) return;
    // Click rounds offsetX/Y but pointermove does not. Keep both hit tests
    // on the same side of a wire when the canvas has a fractional origin.
    const scale=ctx.getTransform().a, rect=box.getBoundingClientRect();
    const x=(e.clientX-rect.left)*scale, y=(e.clientY-rect.top)*scale;
    ctx.lineWidth=10;
    const wire=hit.findLast(r=>ctx.isPointInStroke(r.stroke,x,y));
    if(wire) return wire;
    // Test front to back in reverse paint order.
    return regions.findLast(r=>ctx.isPointInPath(r.face,x,y));
  }
  function indicate(e) {
    if(overLink===e) return;
    overLink=e;
    actions.describe(e);
    schedule();
  }
  box.addEventListener('pointerleave',()=>indicate(null));
  let dragged=false;
  box.addEventListener('click',e=>{
    if(dragged) return;
    const part=partAt(e);
    if(part?.e) actions.inspectFlow(part.e.key);
    else if(part?.level) labelsByLevel[part.level].click();
    else if(part) actions.inspect(part.id);
  });
  box.addEventListener('pointerdown',e=>{
    dragged=false;
    if(!e.isPrimary || (e.button!==0 && e.button!==2)) return;
    drag={x:e.clientX,y:e.clientY,id:e.pointerId,from:{...view},
      pan:e.button===2 || e.shiftKey || box.classList.contains('panning')};
  });
  box.addEventListener('pointermove',e=>{
    if(!drag && e.pointerType==='mouse') {
      const part=partAt(e);
      box.classList.toggle('over-part',Boolean(part));
      indicate(part?.e || null);
    }
    if(!drag || drag.id!==e.pointerId) return;
    const dx=e.clientX-drag.x,dy=e.clientY-drag.y;
    if(!dragged && Math.abs(dx)+Math.abs(dy)<5) return;
    if(!dragged) {indicate(null);box.setPointerCapture(e.pointerId); actions.manual(); dragged=true}
    travel=14;
    const from=drag.from;
    if(drag.pan) {pan(from.panX+dx/width,from.panY+dy/height);return}
    goal.yaw=clamp(from.yaw+dx*.005,-1.23,1.23);
    goal.pitch=clamp(from.pitch-dy*.004,.10,.95);
    schedule();
  });
  const release=e=>{if(drag?.id===e.pointerId) drag=null};
  box.addEventListener('pointerup',release);
  box.addEventListener('pointercancel',release);
  box.addEventListener('contextmenu',e=>e.preventDefault());
  box.addEventListener('keydown',e=>{
    const dir={ArrowUp:[0,-1],ArrowDown:[0,1],ArrowLeft:[-1,0],ArrowRight:[1,0]}[e.key];
    if(!dir || e.altKey || e.metaKey || e.ctrlKey || (dir[0] && !e.shiftKey)) return;
    e.preventDefault(); actions.manual();
    pan(goal.panX+dir[0]*.05,goal.panY+dir[1]*.05);
  });
  function zoom(factor) {
    actions.manual();
    travel=9;goal.zoom=clamp(goal.zoom*factor,.57,2.4);schedule();
  }
  box.addEventListener('wheel',e=>{
    if(e.ctrlKey) return;
    e.preventDefault();zoom(Math.exp(-clamp(e.deltaY,-120,120)*.0016));
  },{passive:false});
  const observer=new ResizeObserver(()=>{resize=true;schedule()});
  observer.observe(box);
  document.addEventListener('visibilitychange',schedule);
  return {
    arrange(on) {
      flat=Number(on);
      if(!model) transition=mix=flat;
      schedule();
    },
    emphasize(key) {emphasis=key;schedule()},
    update(next) {
      if(model?.beat!==next.beat || (!model?.playing && next.playing)) started=performance.now();
      if(model?.beat!==next.beat || model?.selected!==next.selected || model?.selectedLink!==next.selectedLink ||
        model?.hover!==next.hover || model?.edges!==next.edges) {
        indicate(null); emphasis=null;
      }
      model=next;
      const f=next.beat;
      const glyph=f?.compare?f.byte:f?.id==='U1'?f.hits.map(v=>Number(v)+Number(next.numeric)).join(''):
        f?.id[0]==='R'?String(next.total):'';
      token.hidden=!glyph;
      token.textContent=glyph;
      for(const [id,el] of Object.entries(nodes)) {
        const active=next.active.has(id);
        el.classList.toggle('live',active);
        el.classList.toggle('in-level',Boolean(next.group && active && id[0]===next.level));
        el.classList.toggle('changed',next.changed.has(id));
        el.classList.toggle('traced',next.clients.includes(id));
        el.classList.toggle('pending',next.pending.has(id));
        el.classList.toggle('override',Boolean(next.overrides[id]));
        el.lastElementChild.textContent=next.overrides[id] || labels[id];
        el.classList.toggle('now',id===next.beat?.id);
        el.setAttribute('aria-pressed',String(next.pinned && id===next.selected));
        el.setAttribute('aria-label',next.names[id]);
      }
      baseDirty=true;schedule();
    },
    motion(on) {motion=on;schedule()},
    zoom,
    reset() {travel=7;goal={...home};schedule()},
    hold() {goal={...view}},
    follow(id) {
      // Gentle swings around the whole scene. Only explicit Focus zooms in.
      const stage='PJLUR'.indexOf(id[0]);
      travel=1.65;
      goal={...home,yaw:[-.16,-.075,.045,.18,.23][stage],pitch:.35+.022*stage};
      schedule();
    },
    focus(id) {
      travel=7;
      const [x,y,z]=space[id]?position(id,flat):anchors[id];
      const step='PJLUR'.indexOf(id[0]);
      const near=step<0;
      goal={...home,x:x*.73,y:near?1.05:y*.72+1.12,z:z*.6,
        pitch:near ? .76 : .26+.049*step,yaw:clamp(x*.09+(step%2 ? .21 : -.19),-.65,.65),
        zoom:near?1.57:1.55};
      schedule();
    },
    destroy() {
      cancelAnimationFrame(frame);observer.disconnect();
      document.removeEventListener('visibilitychange',schedule);
    }
  };
}
