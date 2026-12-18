// World axes are right, up and toward the viewer. Rotate into the camera's
// orthonormal basis, then divide both image coordinates by the same depth.
function lens({yaw,pitch,distance}) {
  const sin=Math.sin(yaw),cos=Math.cos(yaw),up=Math.sin(pitch),forward=Math.cos(pitch);
  return (x,y,z)=>{
    const r=x*sin+z*cos, depth=r*forward+y*up;
    const s=distance/Math.max(.5,distance-depth);
    return {x:(x*cos-z*sin)*s,y:(r*up-y*forward)*s,s};
  };
}

// Flight uses one scale for both axes, based on the viewport, not the
// projected scene bounds. An orbit preserves the pivot and focal length.
export function orbit(view,w,h) {
  const eye=lens(view);
  const scale=Math.max(1,Math.min((w-24)/14.6,(h-42)/14.2))*view.zoom;
  const cx=w*(.5+view.panX),cy=h*(.52+view.panY);
  function project(x,y,z) {
    const p=eye(x-view.x,y-view.y,z-view.z);
    return {x:cx+p.x*scale,y:cy+p.y*scale,s:p.s};
  }
  return {project,scale};
}

// Explorer's static thumbnail stays fitted to the chip envelope.
export function perspective(view, bounds, viewport) {
  const eye=lens(view);
  const frame=bounds.map(p=>eye(...p));
  const xs=frame.map(p=>p.x),ys=frame.map(p=>p.y);
  const left=Math.min(...xs),right=Math.max(...xs),top=Math.min(...ys),bottom=Math.max(...ys);
  const sx=viewport.w/(right-left), sy=viewport.h/(bottom-top);
  const cx=viewport.cx-(right+left)*sx/2, cy=viewport.cy-(bottom+top)*sy/2;
  function project(a,b,c) {
    const p=eye(a,b,c);
    return {x:cx+p.x*sx,y:cy+p.y*sy,s:p.s};
  }
  return {project,sx,sy};
}

// A common envelope avoids a camera jump when switching processors.
export const chipCorners=[];
for(const i of [-1,1]) for(const j of [-1,1])
  for(const height of [-.24,.61]) chipCorners.push([i*5.76,height,j*2.92]);
