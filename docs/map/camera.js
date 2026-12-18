// Both views project the same world coordinates, including chip hit regions.
// Frame the full scene before applying pan, zoom or an inspection target.
export function perspective(view, bounds, viewport) {
  const {yaw,pitch,distance,x=0,y=0,z=0,zoom=1}=view;
  const sin=Math.sin(yaw),cos=Math.cos(yaw),up=Math.sin(pitch),forward=Math.cos(pitch);
  function eye(x,y,z) {
    const r=x*sin+z*cos, depth=r*forward+y*up;
    const s=distance/Math.max(.5,distance-depth);
    return {x:(x*cos-z*sin)*s,y:(r*up-y*forward)*s,s};
  }
  const frame=bounds.map(([a,b,c])=>eye(a,b-(viewport.aimY||0),c));
  const xs=frame.map(p=>p.x),ys=frame.map(p=>p.y);
  const left=Math.min(...xs),right=Math.max(...xs),top=Math.min(...ys),bottom=Math.max(...ys);
  const sx=viewport.w/(right-left), sy=viewport.h/(bottom-top);
  const cx=viewport.cx-(right+left)*sx/2, cy=viewport.cy-(bottom+top)*sy/2;
  function project(a,b,c) {
    const p=eye(a-x,b-y,c-z);
    return {x:cx+p.x*sx*zoom,y:cy+p.y*sy*zoom,s:p.s};
  }
  return {project,sx:sx*zoom,sy:sy*zoom};
}

// A common envelope avoids a camera jump when switching processors.
export const chipCorners=[];
for(const i of [-1,1]) for(const j of [-1,1])
  for(const height of [-.24,.61]) chipCorners.push([i*5.76,height,j*2.92]);
