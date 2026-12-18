// Exploded cutaways, not floorplans. The small gold marks count CPU workers,
// not specific core IDs. The lane banks show a 64-bit CPU layout or one warp.
// The GPU execution banks show one small cell per SM. Grouping, chip outlines,
// memory packages and all relative sizes are illustrative.
function corners(x,z,w,d,k = 0) {
  const l = x-w/2, r = x+w/2, t = z-d/2, b = z+d/2;
  return k ? [[l+k,t],[r-k,t],[r,t+k],[r,b-k],[r-k,b],[l+k,b],[l,b-k],[l,t+k]]
    : [[l,t],[r,t],[r,b],[l,b]];
}

// Resource, x, z, width, depth, optional worker offset. A repeated resource shares one control.
const boards = {
  ryzen: {
    trim:'#e5a165', substrate:'#482c31',
    outline:[[-5.28,-2.36],[-4.8,-2.84],[-3.4,-2.84],[-3.4,-2.51],[-2.65,-2.51],[-2.65,-2.84],
      [2.65,-2.84],[2.65,-2.51],[3.4,-2.51],[3.4,-2.84],[4.8,-2.84],[5.28,-2.36],
      [5.28,-.48],[4.93,-.48],[4.93,.48],[5.28,.48],[5.28,2.36],[4.8,2.84],
      [3.4,2.84],[3.4,2.51],[2.65,2.51],[2.65,2.84],[-2.65,2.84],[-2.65,2.51],
      [-3.4,2.51],[-3.4,2.84],[-4.8,2.84],[-5.28,2.36],[-5.28,.48],[-4.93,.48],[-4.93,-.48],[-5.28,-.48]],
    blocks:[
      ['scheduler',-3.93,-1.18,1.52,1.72], ['cores',-1.48,-1.13,2.62,1.93], ['cores',1.48,-1.13,2.62,1.93,8],
      ['memory',3.93,-1.18,1.52,1.72], ['cache',-3.11,1.17,2.96,1.83],
      ['lanes',0,1.17,2.7,1.83], ['registers',3.11,1.17,2.96,1.83]
    ]
  },
  i9: {
    trim:'#8dbaff', substrate:'#152f60', outline:corners(0,0,11.44,5.42,.14),
    blocks:[
      ['registers',-4.12,-1.13,1.93,1.94], ['cores',0,-.7,5.58,2.83], ['lanes',4.12,-1.13,1.93,1.94],
      ['scheduler',-4.12,1.13,1.93,1.94], ['cache',0,1.56,5.58,1.14], ['memory',4.12,1.13,1.93,1.94]
    ]
  },
  gb10: {
    trim:'#c0a3ff', substrate:'#38295b', outline:corners(0,0,10.6,5.83,1.22),
    blocks:[
      ['cores',-3.28,-.68,2.61,2.28], ['cores',-.84,-.68,1.82,1.65,10],
      ['registers',1.3,-1.19,2.02,1.72], ['lanes',3.57,-1.19,1.88,1.72],
      ['memory',-2.37,1.64,4.35,1.1], ['cache',1.3,1.04,2.02,2.04], ['scheduler',3.57,1.04,1.88,2.04]
    ]
  },
  ada: {
    trim:'#90dca4', substrate:'#173f42',
    outline:[[-5.31,-2.65],[3.77,-2.65],[4.94,-1.48],[4.94,1.93],[4.48,2.39],[-5.31,2.39]],
    blocks:[
      ['host',-4.51,0,1.1,1.89], ['scheduler',-2.45,-1.21,1.91,1.75], ['cores',.21,-1.21,2.9,1.75],
      ['registers',3.29,-1.21,2.32,1.75], ['cache',-2.45,.99,1.91,1.8],
      ['lanes',.21,.99,2.9,1.8], ['memory',3.29,.99,2.32,1.8]
    ]
  },
  titan: {
    trim:'#f4cc7e', substrate:'#344157', outline:corners(0,-.13,11.52,5.29,.25),
    blocks:[
      ['host',-4.68,-.08,1.3,2.06], ['registers',-2.59,-1.03,2,1.37],
      ['cores',.56,-1.03,3.8,1.37], ['scheduler',3.93,-1.03,2.22,1.37],
      ['lanes',-2.59,.77,2,1.44], ['cache',.56,.77,3.8,1.44], ['memory',3.93,.77,2.22,1.44]
    ]
  },
  'gb10-gpu': {
    trim:'#c0a3ff', substrate:'#38295b',
    outline:[[-5.48,-1.54],[-4.13,-2.89],[4.13,-2.89],[5.48,-1.54],[5.48,1.27],
      [4.51,1.27],[4.51,2.89],[-4.51,2.89],[-4.51,1.27],[-5.48,1.27]],
    blocks:[
      ['host',-4.24,-.36,1.63,2.61], ['cores',-1.78,-1.1,2.65,2], ['scheduler',1.14,-1.1,2.46,2],
      ['registers',3.77,-1.1,2.23,1.77], ['memory',-2.59,1.84,3.38,1.21],
      ['lanes',.33,1.24,2.06,2.09], ['cache',2.93,1.24,2.59,2.09]
    ]
  }
};

export function drawBoard(ctx, project, {gpu, count, device, active, hover, scale, regions=[]}) {
  const anchors = {};
  const hair = Math.max(.45, Math.min(1.3, scale * .012));
  const plane = (x, z, y = 0) => project(x,y,z);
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
    extrude(corners(x,z,w,d,k),y,h,fill,stroke,side);
  }
  function extrude(ring,y,h,fill,stroke,side) {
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
    const center = plane(x,z,y), radius = Math.max(1,r*scale*center.s);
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
  const {trim, substrate, outline, blocks} = boards[device];
  const soc = device === 'gb10' || device === 'gb10-gpu';
  const discrete = gpu && !soc;
  const depth = ([,x,z]) => plane(x,z).y;
  const lit = id => active.has(id) || hover === id;

  function rail(x,z,w,d) {
    slab(x,z,w,d,0,.115,steel,'#bfcad2',.05);
    grid(x,z,w-.08,d-.08,.12,Math.ceil(w*4),Math.ceil(d*4),'#172940',.8,.7);
  }
  function socket(x,z,w,d) {
    slab(x,z,w,d,0,.065,'#0d1627',trim,.14);
    for (const s of [-1,1]) {
      grid(x,z+s*(d/2-.095),w-.39,.12,.07,Math.floor(w*9),1,'#c9a872',.68,.96);
      grid(x+s*(w/2-.095),z,.12,d-.4,.07,1,Math.floor(d*9),'#d8b073',.9,.63);
    }
    slab(x,z,w-.33,d-.33,.07,.155,steel,'#b5cfdf',.13);
    plate(x,z,w-.45,d-.45,.16,dark,'#1a2e47',.08);
  }
  function bolt(x,z) {
    for (const [r,h,color] of [[.205,0,'#061330'],[.17,.01,gold],[.12,.02,steel],[.068,.03,'#101d34']]) {
      const points = Array.from({length:12},(_,i) => plane(x+r*Math.cos(i*Math.PI/6),z+r*Math.sin(i*Math.PI/6),h));
      path(points,finish(points,color));
    }
  }
  function substrateDetails() {
    // Mitered copper traces and land grids, clipped to each package outline.
    ctx.save();
    path(outline.map(([x,z]) => plane(x,z)),'#0a1e3528');
    ctx.clip();
    for (const s of [-1,1]) {
      for (let i=0; i<10; i++) {
        const a = i*.076;
        wire([[-5.5,s*(1.94+a)],[-3.62,s*(1.94+a)],[-2.8,s*(1.12+a)],
          [1.32,s*(1.12+a)],[2.16,s*(1.96+a)],[5.5,s*(1.96+a)]],i%3 ? '#6693ad77' : trim+'88');
        wire([[s*(5.32-a),-2.15],[s*(5.32-a),-1.05],[s*(4.75-a),-.48],[s*(4.75-a),2.13]],'#709bb17a');
      }
      grid(0,s*2.39,8.35,.17,.015,68,1,trim,.68,.78);
      grid(s*4.92,0,.16,4.2,.015,1,30,'#b19682');
      for (const t of [-1,1]) {
        grid(3.84*s,t*.045,2.3,.061,.015,19,1,'#8eabbc');
        bolt(s*(soc ? 4.93 : device==='i9' ? 5.37 : 4.75),t*(soc ? .98 : 2.34));
      }
    }
    ctx.restore();
    if (device==='ryzen') {
      // Matched eight-core chiplets and an exploded view of the cache stack.
      for (const s of [-1,1]) socket(1.48*s,-1.13,2.91,2.52);
      socket(0,1.17,9.87,2.52);
    } else if (device==='i9') {
      socket(0,0,10.91,5.11);
      for (const s of [-1,1]) rail(5.57*s,0,.24,3.68);
    } else if (soc) {
      // The Arm and GPU views share a violet package and a unified-memory edge.
      socket(gpu ? .64 : -2.29,-.77,gpu ? 7.98 : 5.26,3.03);
      grid(0,2.68,7.53,.21,.028,54,1,'#b7b2dc',.75,.95);
      for (const s of [-1,1]) rail(4.99*s,-.2,.34,1.45);
    } else {
      const wide = device==='titan';
      socket(wide ? .69 : -1.14,-.12,wide ? 9.17 : 5.49,wide ? 3.66 : 4.69);
      // Edge connector, keyed gap and I/O bracket on the discrete cards.
      const z = wide ? 2.64 : 2.53;
      for (const [x,w] of [[-3.78,1.07],[-.16,5.76]]) {
        slab(x,z,w,.53,-.18,-.015,'#9b6937','#e8c581');
        grid(x,z,w-.07,.42,.004,Math.floor(w*8),1,'#f3d790',.79,1);
      }
      const x = wide ? -5.68 : -5.27;
      slab(x,-.1,.24,5.48,-.17,.35,steel,'#aabed2');
      grid(x,-.1,.15,4.9,.365,1,14,'#2c4157',.96,.68);
      if (wide) {
        for (const s of [-1,1]) {
          for (let i=0; i<8; i++) {
            const a = -3.27+i*1.1, b = s*2.16-.12;
            const on = lit('memory');
            slab(a,b,.94,.55,0,.19,on ? teal : dark,on ? '#a9ffff' : '#9b9ba0');
            grid(a,b,.79,.41,.195,6,1,on ? '#17688a' : '#587089');
          }
          rail(5.41,s*.96,.39,1.77);
        }
      } else {
        for (const s of [-1,1]) rail(-4.46,s*1.62,1.02,.58);
      }
    }
  }

  ctx.save();
  ctx.lineJoin = 'round';
  extrude(outline,-.24,-.11,'#1a3043',trim,'#121e38');
  extrude(outline,-.11,0,[substrate,'#132747','#0b1c34',substrate],trim,substrate);
  substrateDetails();

  // Paint distant components first. Projected floor y is monotone in depth.
  for (const [id,x,z,w,d,first=0] of [...blocks].sort((a,b) => depth(a)-depth(b))) {
    const on = lit(id);
    const rim = on ? '#76fff5' : '#6486ac', edge = on ? '#24bfcf' : '#455e7b';
    const hot = on ? '#78fef7' : '#829ebd', cold = on ? '#17688a' : '#263955';
    const chip = on ? ['#1a657f','#14304c','#174969'] : dark;
    const h = .295;
    if (on) glow(x,z,.13,1.67,'#00cbf466');
    plate(x,z,w+.14,d+.14,.17,'#070f22',edge,.105);
    slab(x,z,w,d,.065,h,chip,rim,.1,on ? '#147594' : '#314967');
    plate(x,z,w-.13,d-.13,h+.005,on ? '#0c4157' : '#101d35',edge,.06);
    let top = .44;
    if (id==='cores' && !gpu) {
      const cols = soc ? 5 : device==='i9' ? 6 : 4, rows = device==='i9' ? 3 : 2;
      const dx = (w-.18)/cols, dz = (d-.18)/rows;
      if (device==='i9') {
        // The narrow metal links distinguish a mesh from independent tiles.
        grid(x,z,w-.17,d-.17,h+.01,cols,1,trim,.08,.98);
        grid(x,z,w-.17,d-.17,h+.01,1,rows,trim,.98,.08);
      }
      for (let i=0; i<cols*rows; i++) {
        const a = x+(i%cols-(cols-1)/2)*dx, b = z+(Math.floor(i/cols)-(rows-1)/2)*dz;
        const assigned = first+i<count;
        const width = dx*.86;
        slab(a,b,width,dz*.82,h,.41,assigned ? on ? teal : steel : dark,edge,.035);
        plate(a,b,width*.86,dz*.67,.415,cold);
        grid(a,b-dz*.09,width*.73,dz*.36,.42,soc ? 2 : 3,1,assigned ? hot : '#3c506b',.73,.92);
        plate(a,b+dz*.21,width*.69,dz*.105,.43,assigned ? '#ffce77' : '#0a1429');
      }
    } else if (id==='cores') {
      // 2 × (6 + 5), 3 × 24 and 2 × 24, respectively. The trenches make
      // relative parallelism visible, without copying a physical floorplan.
      const groups = device==='titan' ? 3 : 2;
      const size = (w-.2)/groups;
      for (let i=0; i<groups; i++) {
        const a = x+(i-(groups-1)/2) * size;
        slab(a,z,size*.92,d-.27,h,.4,on ? teal : steel,rim,.06);
        for (const s of [-1,1]) {
          const b = z+s*(d-.26)*.23;
          plate(a,b,size*.8,(d-.26)*.4,.405,cold);
          const cols = device==='ada' && s>0 ? 5 : 6;
          grid(a,b,size*.12*cols,(d-.26)*.33,.41,cols,device==='ada' ? 1 : 2,hot,.76,.76);
        }
        plate(a,z,size*.64,.049,.42,on ? '#fbffff' : trim);
      }
    } else if (id==='lanes') {
      const n = gpu ? 16 : soc ? 2 : 8, dx = (w-.25)/n;
      for (let i=0; i<n; i++) {
        const a = x+(i-(n-1)/2)*dx;
        slab(a,z,dx*.83,d-.33,h,.395,on ? teal : steel,rim,.019);
        grid(a,z,dx*.66,d-.5,.4,1,gpu ? 2 : 5,cold,.96,.79);
        grid(a,z,dx*.43,d-.5,.41,1,gpu ? 2 : 5,hot,.77,.53);
      }
    } else if (id==='registers') {
      plate(x,z,w-.27,d-.28,h+.01,cold,edge);
      grid(x,z,w-.33,d-.39,h+.015,12,8,on ? '#89fff4' : '#b0a7d6',.72,.69);
    } else if (id==='cache') {
      if (device==='ryzen') {
        for (let i=0; i<3; i++) {
          const y = h+i*.089;
          slab(x,z,w-.2-i*.081,d-.22-i*.065,y,y+.08,on ? teal : steel,on ? rim : trim,.075);
        }
        top = .61;
        plate(x,z,w-.5,d-.47,top-.036,cold,edge);
        grid(x,z,w-.6,d-.58,top-.03,10,5,on ? hot : '#cab192',.8,.79);
      } else {
        const n = Math.round(d*3), dz = (d-.25)/n;
        for (let i=0; i<n; i++) {
          const b = z+(i-(n-1)/2)*dz;
          slab(x,b,w-.31,dz*.75,h,.395,on ? teal : steel,edge,.035);
          grid(x,b,w-.44,dz*.55,.4,8,1,cold,.78,.85);
        }
      }
    } else if (id==='memory') {
      const cols = soc ? 5 : 2, rows = soc ? 1 : 2;
      const dx = (w-.2)/cols, dz = (d-.2)/rows;
      for (let i=0; i<cols*rows; i++) {
        const a = x+(i%cols-(cols-1)/2)*dx, b = z+(Math.floor(i/cols)-(rows-1)/2)*dz;
        slab(a,b,dx*.86,dz*.83,h,.38,chip,edge,.035);
        grid(a,b,dx*.74,dz*.62,.39,5,1,on ? '#4edfe5' : '#536f99',.7,.9);
        wire([[a-dx*.35,b-dz*.3],[a+dx*.35,b-dz*.3]],hot,.395);
      }
    } else if (id==='scheduler') {
      const dz = (d-.26)/4;
      for (let i=0; i<4; i++) {
        const b = z+(i-1.5)*dz;
        slab(x,b,w-.29,dz*.78,h,.36,chip,edge,.025);
        grid(x,b,w-.49,dz*.56,.366,7,1,on ? '#5dfcef' : '#8e9fbd',.82,.8);
        plate(x-(w-.49)*.43,b,(w-.49)/9,dz*.52,.37,on ? '#e7fffe' : '#eec285');
      }
    } else if (soc) {
      // Expose both Arm banks alongside the GPU in the unified package.
      for (const s of [-1,1]) {
        const b = z+s*.535;
        slab(x,b,1.34,.92,h,.4,on ? teal : steel,rim,.04);
        plate(x,b,1.22,.81,.41,cold,edge);
        grid(x,b,1.18,s<0 ? .8 : .59,.42,5,2,hot,.76,.8);
      }
    } else {
      slab(x,z,w-.31,d-.44,h,.37,on ? teal : steel,rim,.04);
      plate(x,z,w-.49,d-.64,.385,chip,edge);
      grid(x,z,w-.57,d-.75,.395,3,3,hot);
    }
    anchors[id] = [x,top,z];
    // Both halves of a split bank lead to the same inspector. Use the
    // projected face, not the much smaller label, as the pointer target.
    const face=new Path2D();
    for (const [a,b] of corners(x,z,w,d,.1)) {
      const p=plane(a,b,top);
      face.lineTo(p.x,p.y);
    }
    regions.push({id,face});
    if (on) {
      glow(x,z,top,.64+w*.2,hover===id ? '#bcffff77' : '#00e7f733');
      const p = corners(x,z,w+.09,d+.09,.08);
      wire([...p,p[0]],hover===id ? '#f7ffff' : '#74fbff',h+.018,hair*1.45);
    }
  }
  // One joint control for both chiplets or both classes of Arm cores.
  if (device==='ryzen') anchors.cores = [0,.44,-1.13];
  if (device==='gb10') anchors.cores = [-2.5,.44,-.68];
  // Keep the longer labels apart on narrow displays. Terminate the tubes
  // slightly off-center, still inside each component's visible surface.
  const narrow = Math.max(0,Math.min(1,(36-scale)/6));
  function offset(id,dx,dz=0) {
    anchors[id][0] += dx*narrow;
    anchors[id][2] += dz*narrow;
  }
  if (device==='gb10') {
    offset('registers',-.29);
    offset('lanes',.29);
  } else if (device==='gb10-gpu') {
    offset('lanes',-.14);
    offset('cache',.43);
    offset('memory',-.34);
  } else if (discrete) {
    offset('host',-.16,.41);
    if (device==='ada') {
      offset('scheduler',0,-.42);
      offset('cache',-.35,.43);
      offset('lanes',.23);
      offset('memory',.19);
    } else {
      offset('registers',0,-.42);
      offset('lanes',0,.43);
    }
  }
  ctx.restore();
  return anchors;
}
