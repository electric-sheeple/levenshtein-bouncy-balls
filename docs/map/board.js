// A cutaway, not a floorplan. The team tiles denote workers, the lane bank
// shows 64-bit CPU lanes or a single 32-thread warp. Other counts are symbolic.
export function drawBoard(ctx, project, {gpu, count, device, active, hover, scale}) {
  const anchors = {};
  const hair = Math.max(.45, Math.min(1.3, scale * .012));
  const plane = (x, z, y = 0) => project(x,y,z);
  const corners = (x,z,w,d,k = 0) => {
    const l = x-w/2, r = x+w/2, t = z-d/2, b = z+d/2;
    return k ? [[l+k,t],[r-k,t],[r,t+k],[r,b-k],[r-k,b],[l+k,b],[l,b-k],[l,t+k]]
      : [[l,t],[r,t],[r,b],[l,b]];
  };
  function path(points, fill, stroke, weight = hair) {
    ctx.beginPath();
    for (const p of points) ctx.lineTo(p.x,p.y);
    if (fill) {
      ctx.closePath();
      ctx.fillStyle = fill;
      ctx.fill();
    }
    if (stroke) {
      ctx.lineWidth = weight;
      ctx.strokeStyle = stroke;
      ctx.stroke();
    }
  }
  function finish(points, color) {
    if (!Array.isArray(color)) return color;
    const a = points[0], b = points[points.length/2];
    const g = ctx.createLinearGradient(a.x,a.y,b.x,b.y);
    color.forEach((c,i) => g.addColorStop(i/(color.length-1),c));
    return g;
  }
  function plate(x,z,w,d,y,fill,stroke,k = 0) {
    const top = corners(x,z,w,d,k).map(([a,b]) => plane(a,b,y));
    path(top,finish(top,fill),stroke);
  }
  // Suppress hidden facets using the projected winding, including while orbiting.
  function slab(x,z,w,d,y,h,fill,stroke,k = .04,side = '#253a57') {
    const ring = corners(x,z,w,d,k);
    const top = ring.map(([a,b]) => plane(a,b,h)), base = ring.map(([a,b]) => plane(a,b,y));
    top.forEach((a,i) => {
      const j = (i+1)%top.length, b = top[j], c = base[j];
      if ((b.x-a.x)*(c.y-b.y) < (b.y-a.y)*(c.x-b.x)) {
        const face = [a,b,c,base[i]];
        path(face,side);
        if (ring[i][0] === ring[j][0]) path(face,'#060d23a0');
        else if (ring[i][1] !== ring[j][1]) path(face,'#c7e5ff38');
      }
    });
    path(top,finish(top,fill),stroke);
  }
  function wire(points,color,y = .008,width = hair) {
    path(points.map(([x,z]) => plane(x,z,y)),null,color,width);
  }
  function glow(x,z,y,r,color) {
    const center = plane(x,z,y), radius = Math.max(1,r*scale);
    const g = ctx.createRadialGradient(center.x,center.y,0,center.x,center.y,radius);
    g.addColorStop(0,color);
    g.addColorStop(1,'#23bcff00');
    ctx.fillStyle = g;
    ctx.fillRect(center.x-radius,center.y-radius,radius*2,radius*2);
  }
  // Draw a whole grid as one path. Used for the land grid, memory pins and registers.
  function grid(x,z,w,d,y,n,m,color,fx = .65,fz = .65) {
    ctx.beginPath();
    for (let i = 0; i < n; ++i) for (let j = 0; j < m; ++j) {
      const px = x+w*((i+.5)/n-.5), pz = z+d*((j+.5)/m-.5);
      const points = corners(px,pz,fx*w/n,fz*d/m);
      points.forEach(([a,b],corner) => {
        const p = plane(a,b,y);
        if (corner === 0) ctx.moveTo(p.x,p.y);
        else ctx.lineTo(p.x,p.y);
      });
      ctx.closePath();
    }
    ctx.fillStyle = color;
    ctx.fill();
  }
  const steel = ['#a2b9cb','#385676','#7394af','#1d395b'];
  const gold = ['#fde0a3','#9a6636','#f3c583'];
  const dark = ['#233456','#0e1930','#16294c'];
  const teal = ['#69fff3','#23cbdf','#137fa6'];
  const modules = [
    // id, x, z, width, depth
    ['scheduler',-2.37,-1.09,2.12,1.76], ['cores',.41,-1.09,2.99,1.76],
    ['cache',-2.37,1.09,2.12,1.76], ['lanes',.41,1.09,2.99,1.76],
    ['registers',3.65,-1.09,2.13,1.76], ['memory',3.65,1.09,2.13,1.76]
  ];
  if (gpu) modules.push(['host',-4.81,0,1.28,1.7]);
  ctx.save();
  ctx.lineJoin = 'round';
  // Multi-layer substrate, plated edge and bands of gold contacts.
  slab(0,0,11.6,5.9,-.24,-.12,'#183256','#3d6788',.34,'#0e203c');
  slab(0,0,11.6,5.9,-.12,0,['#192f52','#153051','#0e2141','#203956'],'#6796b7',.34,'#1f3a5b');
  plate(0,0,11.47,5.77,.002,'#0d213752','#2e5a80',.31);
  for (const s of [-1,1]) {
    for (let i = 0; i < 5; i++) grid(-4.2+i*2.1,s*2.82,1.94,.14,.012,16,1,'#d7ad70',.72,1);
    grid(s*5.65,0,.13,4.24,.012,1,29,'#cb9a63',1,.65);
    for (const t of [-1,1]) {
      // Through-holes and four retaining screws, not camera-facing circles.
      const x = s*5.31,z = t*2.49;
      for (const [r,h,color] of [[.248,0,'#061330'],[.205,.01,gold],[.137,.02,steel],[.079,.03,'#101d34']]) {
        const points = Array.from({length:12},(_,i) => plane(x+r*Math.cos(i*Math.PI/6),z+r*Math.sin(i*Math.PI/6),h));
        path(points,finish(points,color));
      }
      for (let i = 0; i < 7; i++) {
        const a = i*.079;
        wire([[s*1.04,t*(2.3+a*.7)],[s*3.71,t*(2.3+a*.7)],
          [s*(4.03+a*.5),t*(1.98+a*.2)],[s*4.77,t*(1.98+a*.2)]], '#355f82');
        wire([[s*(5.48-a),t*2.12],[s*(5.48-a),t*(1.57-a*.5)],
          [s*(4.9-a),t*(.99-a*.5)],[s*3.46,t*(.99-a*.5)]], i%3 ? '#3b6487' : '#6c92a5');
      }
      grid(s*5.243,t*2.12,.553,.08,.018,7,1,'#c7a268');
      grid(s*4.62,t*2.46,.75,.32,.018,6,2,'#90aec2',.52,.46);
    }
    // Address and data buses with equal-pitch, mitered bends.
    for (let i = 0; i < 6; i++) {
      const a = i*.069;
      wire([[-5.39,s*(.13+a)],[-3.84,s*(.13+a)],[-3.61,s*(.36+a)],
        [2.12,s*(.36+a)],[2.35,s*(.13+a)],[5.16,s*(.13+a)]], '#6288ac');
      wire([[s*(4.04+a),-1.6],[s*(4.04+a),-.61],[s*(4.26+a),-.39],[s*(4.26+a),1.53]],'#366689');
    }
    for (const x of [-5.39,5.16]) grid(x,s*.303,.067,.414,.018,1,6,'#c7a268');
    plate(-4.21,s*1.56,.54,.145,.022,'#3f5b75');
    grid(-4.21,s*1.56,.414,.117,.023,6,1,'#cbaf74');
    for (let i = 0; i < 3; i++) {
      const x = 2.78+i*.78;
      slab(x,s*2.38,.56,.27,.01,.095,dark,'#486580');
      grid(x,s*2.38,.51,.19,.1,3,1,'#899fae',.64,.8);
    }
  }
  // Socket, contact rows, a machined lip and the exposed inner die.
  slab(-.76,0,6.21,5.02,0,.08,'#0c182c','#567a95',.18);
  for (const s of [-1,1]) {
    grid(-.76,2.398*s,5.8,.14,.083,52,1,'#c9a872',.68,.96);
    grid(-.76+3*s,0,.14,4.54,.083,1,38,'#d8b073',.9,.63);
  }
  slab(-.76,0,5.91,4.64,.08,.17,steel,'#b5cfdf',.14);
  plate(-.76,0,5.77,4.5,.18,dark,'#1a2e47',.1);
  grid(-.76,0,5.55,.18,.19,43,1,'#769fbc');
  grid(-1.19,0,.14,4,.19,1,33,'#6686aa');
  if (!gpu) {
    for (let i = 0; i < 5; i++) {
      const z = (i-2)*.73;
      slab(-4.8,z,.8,.5,.006,.16,dark,'#4e7597');
      grid(-4.8,z,.74,.43,.17,4,1,'#6f8da7',.7,.85);
      grid(-4.8,z,.74,.23,.18,4,1,'#2a4163',.76,1);
    }
  }
  // Paint distant components first. The projected floor's screen y is
  // monotonic along the depth axis even as the camera moves around the socket.
  const depth = ([,x,z]) => plane(x,z).y;
  for (const [id,x,z,w,d] of modules.sort((a,b) => depth(a)-depth(b))) {
    const on = active.has(id) || hover === id;
    const rim = on ? '#76fff5' : '#6486ac', edge = on ? '#24bfcf' : '#455e7b';
    const hot = on ? '#78fef7' : '#829ebd', cold = on ? '#17688a' : '#263955';
    const chip = on ? ['#1a657f','#14304c','#174969'] : dark;
    const inner = ['cores','cache','lanes','scheduler'].includes(id);
    const h = inner ? .3 : .24;
    if (on) glow(x,z,.13,1.8,'#00cbf466');
    plate(x,z,w+.14,d+.14,inner ? .195 : .02,'#070f22',edge,.105);
    if (!inner) {
      for (const s of [-1,1]) grid(x,z+s*(d/2+.065),w-.12,.2,.04,16,1,'#e1b478');
      slab(x,z,w+.11,d+.02,.05,.13,steel,'#738eaa',.06);
    }
    slab(x,z,w,d,inner ? .2 : .13,h,chip,rim,.1,on ? '#147594' : '#314967');
    plate(x,z,w-.13,d-.13,h+.005,on ? '#0c4157' : '#101d35',edge,.06);
    if (id === 'cores') {
      const n = gpu ? 16 : count;
      const cols = n === 1 ? 1 : n%5 === 0 ? 5 : 4, rows = n/cols;
      const dx = (w-.2)/cols, dz = (d-.2)/rows;
      for (let i = 0; i < n; i++) {
        const a = x+(i%cols-(cols-1)/2)*dx, b = z+(Math.floor(i/cols)-(rows-1)/2)*dz;
        const little = !gpu && n === 20 && i >= 10;
        const width = dx*(little ? .78 : .91);
        slab(a,b,width,dz*.85,h,.4,on ? teal : steel,edge,.035);
        plate(a,b,width*.88,dz*.66,.405,cold);
        grid(a,b,width*.8,dz*.49,.41,gpu ? 4 : 3,n === 1 ? 5 : 1,hot,.68,.78);
      }
    } else if (id === 'lanes') {
      const n = gpu ? 16 : device === 'gb10' ? 2 : 8, dx = (w-.29)/n;
      for (let i = 0; i < n; i++) {
        const a = x+(i-(n-1)/2)*dx;
        slab(a,z,dx*.83,d-.33,h,.395,on ? teal : steel,rim,.026);
        grid(a,z,dx*.66,d-.5,.4,1,gpu ? 2 : 5,cold,.96,.79);
        grid(a,z,dx*.43,d-.5,.41,1,gpu ? 2 : 5,hot,.77,.53);
      }
    } else if (id === 'registers') {
      plate(x,z,w-.27,d-.28,h+.01,cold,edge);
      grid(x,z,w-.33,d-.39,h+.015,12,8,on ? '#89fff4' : '#b0a7d6',.72,.69);
    } else if (id === 'cache') {
      for (let i = 0; i < 6; i++) {
        const b = z+(i-2.5)*.252;
        slab(x,b,w-.31,.18,h,.395,on ? teal : steel,edge,.035);
        grid(x,b,w-.44,.12,.4,8,1,cold,.78,.85);
      }
    } else if (id === 'memory') {
      for (const a of [-1,1]) for (const b of [-1,1]) {
        const xx = x+.47*a, zz = z+.39*b;
        slab(xx,zz,.84,.65,h,.355,chip,edge,.035);
        grid(xx,zz,.74,.5,.362,5,1,on ? '#4edfe5' : '#466792',.7,.9);
        wire([[xx-.34,zz-.24],[xx+.34,zz-.24]],hot,.37);
      }
    } else if (id === 'scheduler') {
      for (let i = 0; i < 4; i++) {
        const b = z+(i-1.5)*.36;
        slab(x,b,1.76,.28,h,.36,chip,edge,.025);
        grid(x,b,1.59,.18,.366,7,1,on ? '#5dfcef' : '#8e9fbd',.82,.8);
        plate(x-.68,b,.185,.16,.37,on ? '#e7fffe' : '#eec285');
      }
    } else {
      slab(x,z,.94,1.27,h,.34,on ? teal : steel,rim,.04);
      plate(x,z,.79,1.12,.345,chip,edge);
      grid(x,z,.64,.92,.35,3,3,hot);
    }
    anchors[id] = [x,.44,z];
    if (on) {
      glow(x,z,.46,1.25,hover === id ? '#bcffff77' : '#00e7f733');
      const p = corners(x,z,w+.09,d+.09,.08);
      wire([...p,p[0]],hover === id ? '#f7ffff' : '#74fbff',h+.018,hair*1.45);
    }
  }
  ctx.restore();
  return anchors;
}
