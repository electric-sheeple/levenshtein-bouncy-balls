// The stage and the board share a perspective camera. Canvas draws the wiring;
// the projected controls are real buttons for touch, focus and keyboard input.
import {drawBoard} from './board.js';
import {edges} from './switches.js';
import {partName} from './diagram.js';

export const colors = {P:'#46f3cf', J:'#62bcff', L:'#be98ff', U:'#ffb15e', R:'#ff7ba0'};
const clamp = (x,lo,hi) => Math.min(hi,Math.max(lo,x));
const tau = Math.PI * 2;
const home = {yaw:.22, pitch:.40, x:0, y:4.38, z:0, zoom:1};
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
const space = {};
layers.forEach((row,i) => row.forEach((id,j) => {
  const t = 2*j/(row.length-1)-1;
  const x = t * [2.8,4.7,5.25,4.98,1.55][i];
  const z = .72*Math.sin(t*4.4+i*2.7) - x*.18;
  space[id] = [x, 7.57-i*1.22 + .085*Math.cos(j*2.8+i*1.42), z];
}));

function camera(view,w,h) {
  const {yaw,pitch,zoom} = view;
  const sin = Math.sin(yaw), cos = Math.cos(yaw), up = Math.sin(pitch), forward = Math.cos(pitch);
  const sx = Math.min(w/14.3,h/8.2)*zoom, sy = Math.min(h/12.3,w/7.6)*zoom;
  function project(x,y,z) {
    x -= view.x; y -= view.y; z -= view.z;
    const r = x*sin+z*cos, depth = r*forward+y*up;
    const s = 23/Math.max(3,23-depth);
    return {x:w/2+(x*cos-z*sin)*sx*s, y:h*.45+(r*up-y*forward)*sy*s, s};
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

function curve(a,b,c,d) {
  return t => {
    const u=1-t, v=u*u*u, w=3*u*u*t, x=3*u*t*t, y=t*t*t;
    return {x:v*a.x+w*b.x+x*c.x+y*d.x, y:v*a.y+w*b.y+x*c.y+y*d.y};
  };
}

// A faint sheath, bright filament and moving quanta. Travel speed is
// illustrative; it deliberately does not encode the recorded wall time.
function tube(ctx,a,b,c,d,color,power,phase,energy=false) {
  const point=curve(a,b,c,d);
  ctx.beginPath();ctx.moveTo(a.x,a.y);ctx.bezierCurveTo(b.x,b.y,c.x,c.y,d.x,d.y);
  const stroke=(width,shade) => {ctx.strokeStyle=shade;ctx.lineWidth=width;ctx.stroke()};
  if (!power) {stroke(.78,'#8baada30');return}
  if (energy) {
    stroke(14,color+'13'); stroke(7,color+'35'); stroke(2.8,color+'ab'); stroke(.9,'#efffff');
  } else {
    stroke(power===2?8:4,color+'1c'); stroke(power===2?2.15:1.5,color+(power===2?'fa':'b9'));
  }
  const n=energy?3:1;
  for(let i=0;i<n;++i) {
    const t=(phase+i/n)%1;
    const p=point(t);
    if(energy || power===2) {
      glow(ctx,p.x,p.y,energy?12:7,color+'bd');
      for (let j=1;j<=6;j++) {
        const q=point(Math.max(0,t-j*.012));
        line(ctx,q,point(Math.max(0,t-(j-1)*.012)),color+'8c',2*(1-j/7));
      }
    }
    ctx.beginPath();ctx.arc(p.x,p.y,energy?2.45:power===2?2:1.55,0,tau);
    ctx.fillStyle=energy?'#fff':color;ctx.fill();
  }
}

function wires(ctx,points,model,origin,time,sx,sy) {
  const {active,selected,preview}=model;
  const current=preview || selected;
  for(const id of layers[0]) {
    const end=points[id], dx=end.x-origin.x;
    tube(ctx,origin,{x:origin.x+dx*.17,y:origin.y+sy*.54},
      {x:end.x-dx*.09,y:end.y-sy*.66},end,colors.P,active.has(id)?1:0,time*.46);
  }
  for(const [i,[from,to]] of edges.entries()) {
    const a=points[from], d=points[to];
    const on=active.has(from)&&active.has(to);
    const power=on?(from===current||to===current?2:1):0;
    const dx=d.x-a.x,dy=d.y-a.y;
    let b,c;
    if (from[0]==='P' && to==='R2') {
      const x=origin.x+(from==='P1'?1:-1)*sx*7.7;
      b={x,y:a.y+dy*.10}; c={x,y:d.y-dy*.04};
    } else if (from[0]===to[0]) {
      const bend=(i%2 ? .42 : -.42)*sy*clamp(Math.abs(dx)/sx*.47,.7,1.65);
      b={x:a.x+dx*.27,y:a.y+bend}; c={x:d.x-dx*.25,y:d.y+bend};
    } else {
      const bend=Math.sin(i*234)*sx*.52;
      b={x:a.x+bend,y:a.y+dy*.64}; c={x:d.x-bend,y:d.y-dy*.54};
    }
    tube(ctx,a,b,c,d,colors[from[0]],power,time*.38+i*.641);
  }
}

function lightning(ctx,start,end,time,idx,unit) {
  const dx=end.x-start.x,dy=end.y-start.y;
  const bend=unit*(idx%2?1:-1)*.54;
  const b={x:start.x+dx*.10+bend,y:start.y+dy*.50};
  const c={x:end.x-dx*.06-bend,y:end.y-dy*.55};
  tube(ctx,start,b,c,end,'#53e4ff',2,time*.36+.23*idx,true);
  const point=curve(start,b,c,end);
  ctx.beginPath();
  for(let i=0;i<=36;i++){
    const t=i/36, p=point(t);
    ctx.lineTo(p.x+Math.sin(i*4.5+time*5)*Math.sin(t*Math.PI)*4,p.y);
  }
  ctx.strokeStyle='#a1f7ff99';ctx.lineWidth=.9;ctx.stroke();
  glow(ctx,end.x,end.y,unit*.7,'#49e9ffbb');
  ctx.beginPath();ctx.ellipse(end.x,end.y,13,5,0,0,tau);ctx.strokeStyle='#bdffff';ctx.stroke();
}

// Resolve projected label collisions in screen space, without changing the
// order of edges or mutating the model when a camera move lines up two nodes.
function positions(project,radius) {
  const points=Object.fromEntries(Object.entries(space).map(([id,p])=>[id,project(...p)]));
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
  const nodes={}, chips={};
  let view={...home}, goal={...home}, model, frame, last=0, time=0, travel=7;
  let width=0, height=0, resize=true, baseDirty=true, anchors={}, lens, layout, drag;
  const reduce=matchMedia('(prefers-reduced-motion: reduce)');
  let motion=!reduce.matches;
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
  function paintBase() {
    lens=camera(view,width,height);
    const {project,sx,sy}=lens;
    atmosphere(bg,width,height,project);
    anchors=drawBoard(bg,project,{...model.target,active:model.parts,hover:model.hover,scale:sx});
    for(const id of Object.keys(chips)) chips[id].hidden=!(id in anchors);
    for(const [id,p] of Object.entries(anchors)) {
      const el=chips[id] ||= button('chip-pin',id,'chip');
      const hot=model.parts.has(id);
      el.hidden=false;
      el.classList.toggle('hot',hot);
      el.textContent=partName(id,model.target.gpu);
      el.setAttribute('aria-label','Inspect '+el.textContent);
      const screen=project(...p);
      place(el,{x:screen.x,y:screen.y+Math.min(14,sy*.23)});
    }
    layout=positions(project,clamp(Math.min(sx,sy)*1.12,width<=620?35:48,61));
    const showNames=width>650 && height>510 && Math.abs(view.yaw)<.61;
    for(const [id,p] of Object.entries(layout)) {
      const el=nodes[id];
      place(el,p);
      // Suppress a secondary label rather than painting over another switch.
      el.classList.toggle('named',showNames && !Object.values(layout).some(q =>
        q!==p && q.y>p.y+5 && q.y<p.y+49 && Math.abs(q.x-p.x)<49));
    }
    const sky=project(0,8.85,0);
    place(problem,{x:sky.x,y:sky.y});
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
      const offset=Math.min(sy*.04,2.4)*Math.sin(phase);
      points[id]={x:p.x,y:p.y+offset};
      el.firstElementChild.style.transform='translateY('+offset+'px)';
    }
    ctx.drawImage(backdrop,0,0,width,height);
    const sky=project(0,8.85,0);
    wires(ctx,points,model,{x:sky.x,y:sky.y+20},time,sx,sy);
    if(model.hover) {
      // Trace a component back to every decision that uses it.
      const end=project(...anchors[model.hover]);
      model.clients.forEach((id,i)=>lightning(ctx,points[id],end,time,i,sx));
    } else {
      const start=points[model.preview||model.selected];
      [...model.parts].forEach((id,i)=>lightning(ctx,start,project(...anchors[id]),time,i,sx));
    }
    if(moving || motion) schedule();
  }

  function orbit(e) {
    if(!drag || drag.id!==e.pointerId) return;
    const dx=e.clientX-drag.x,dy=e.clientY-drag.y;
    if(!drag.moved && Math.abs(dx)+Math.abs(dy)<5) return;
    if(!drag.moved) {box.setPointerCapture(e.pointerId); actions.interrupt(); drag.moved=true}
    travel=12;
    goal.yaw=clamp(drag.yaw+dx*.005,-1.23,1.23);
    goal.pitch=clamp(drag.pitch-dy*.004,.10,.95);
    schedule();
  }
  box.addEventListener('pointerdown',e=>{
    if(e.button!==0 || e.target.closest('.camera, .flight-tip')) return;
    drag={x:e.clientX,y:e.clientY,id:e.pointerId,yaw:goal.yaw,pitch:goal.pitch};
  });
  box.addEventListener('pointermove',orbit);
  const release=()=>{drag=null};
  box.addEventListener('pointerup',release);
  box.addEventListener('pointercancel',release);
  function zoom(factor) {
    actions.interrupt();
    travel=9;goal.zoom=clamp(goal.zoom*factor,.67,2.1);schedule();
  }
  box.addEventListener('wheel',e=>{
    if(e.ctrlKey) return;
    e.preventDefault();zoom(Math.exp(-clamp(e.deltaY,-120,120)*.0016));
  },{passive:false});
  const observer=new ResizeObserver(()=>{resize=true;schedule()});
  observer.observe(box);
  document.addEventListener('visibilitychange',schedule);
  return {
    update(next) {
      model=next;
      for(const [id,el] of Object.entries(nodes)) {
        const active=next.active.has(id);
        el.classList.toggle('live',active);
        el.classList.toggle('changed',next.changed.has(id));
        el.classList.toggle('traced',next.clients.includes(id));
        el.classList.toggle('pending',next.pending.has(id));
        el.classList.toggle('override',Boolean(next.overrides[id]));
        el.lastElementChild.textContent=next.overrides[id] || labels[id];
        el.setAttribute('aria-pressed',String(id===next.selected));
        el.setAttribute('aria-label',next.names[id]);
      }
      baseDirty=true;schedule();
    },
    motion(on) {motion=on;schedule()},
    zoom,
    reset() {travel=7;goal={...home};schedule()},
    focus(id,flight=false) {
      travel=flight?1.52:7;
      const [x,y,z]=space[id] || anchors[id];
      const step='PJLUR'.indexOf(id[0]);
      const near=step<0;
      goal={x:x*(flight ? .42 : .73),y:near?1.05:y*.72+1.12,z:z*.6,
        pitch:near ? .76 : .26+.049*step,yaw:clamp(x*.09+(step%2 ? .21 : -.19),-.65,.65),
        zoom:near?1.57:flight?1.29:1.55};
      schedule();
    },
    destroy() {
      cancelAnimationFrame(frame);observer.disconnect();
      document.removeEventListener('visibilitychange',schedule);
    }
  };
}
