// Climate Lab visual layout: pure geometry and configuration helpers (#122). No DOM, no HA, no network, no SVG content.
// Coordinates are normalized to the image: x and y in [0, 1] (0 and 1 are valid). Every function is immutable and returns
// null or an error list instead of throwing on bad input, so a malformed stored layout can never break the card.
(function(root){
'use strict';
const GEOMETRY_VERSION=1,MAX_VERTICES=64,MAX_HOLES=8,MAX_MASKS=8,MAX_DIMENSION=16384,EPS=1e-12,AREA_MIN=1e-9;
const MAX_REGIONS=256,MAX_REGION_RINGS=64,MAX_RING_VERTICES=2048,MAX_REGION_SURFACE_VERTICES=20000;
const FORBIDDEN=new Set(['__proto__','constructor','prototype']);
const mapping=v=>v!==null&&typeof v==='object'&&!Array.isArray(v);
const own=(o,k)=>Object.prototype.hasOwnProperty.call(o,k);
const num=v=>typeof v==='number'&&Number.isFinite(v);
function validPoint(p){return Array.isArray(p)&&p.length===2&&num(p[0])&&num(p[1])&&p[0]>=0&&p[0]<=1&&p[1]>=0&&p[1]<=1;}
function pointerToNormalized(e,box){
 if(!e||!box||![e.clientX,e.clientY,box.left,box.top,box.width,box.height].every(num)||box.width<=0||box.height<=0)return null;
 const c=v=>Math.min(1,Math.max(0,v));
 return [c((e.clientX-box.left)/box.width),c((e.clientY-box.top)/box.height)];
}
const same=(a,b)=>a[0]===b[0]&&a[1]===b[1];
const cross=(o,a,b)=>(a[0]-o[0])*(b[1]-o[1])-(a[1]-o[1])*(b[0]-o[0]);
function onSegment(a,b,p){return Math.abs(cross(a,b,p))<=EPS&&p[0]>=Math.min(a[0],b[0])-EPS&&p[0]<=Math.max(a[0],b[0])+EPS&&p[1]>=Math.min(a[1],b[1])-EPS&&p[1]<=Math.max(a[1],b[1])+EPS;}
function segmentsTouch(a,b,c,d){
 const d1=cross(a,b,c),d2=cross(a,b,d),d3=cross(c,d,a),d4=cross(c,d,b);
 if(((d1>EPS&&d2<-EPS)||(d1<-EPS&&d2>EPS))&&((d3>EPS&&d4<-EPS)||(d3<-EPS&&d4>EPS)))return true;
 return onSegment(a,b,c)||onSegment(a,b,d)||onSegment(c,d,a)||onSegment(c,d,b);
}
function area(poly){let s=0;for(let i=0;i<poly.length;i++){const a=poly[i],b=poly[(i+1)%poly.length];s+=a[0]*b[1]-b[0]*a[1];}return Math.abs(s)/2;}
function validPolygon(poly){
 if(!Array.isArray(poly)||poly.length<3||poly.length>MAX_VERTICES||!poly.every(validPoint))return false;
 for(let i=0;i<poly.length;i++)for(let j=i+1;j<poly.length;j++)if(same(poly[i],poly[j]))return false;
 if(area(poly)<AREA_MIN)return false;
 const n=poly.length;
 for(let i=0;i<n;i++)for(let j=i+1;j<n;j++){
  if(j===i+1||(i===0&&j===n-1))continue;
  if(segmentsTouch(poly[i],poly[(i+1)%n],poly[j],poly[(j+1)%n]))return false;
 }
 return true;
}
// 1 inside, 0 on the boundary, -1 outside
function locate(p,poly){
 let inside=false;
 for(let i=0,j=poly.length-1;i<poly.length;j=i++){
  const a=poly[i],b=poly[j];
  if(onSegment(a,b,p))return 0;
  if((a[1]>p[1])!==(b[1]>p[1])&&p[0]<(b[0]-a[0])*(p[1]-a[1])/(b[1]-a[1])+a[0])inside=!inside;
 }
 return inside?1:-1;
}
function edgesTouch(p,q){
 for(let i=0;i<p.length;i++)for(let j=0;j<q.length;j++)if(segmentsTouch(p[i],p[(i+1)%p.length],q[j],q[(j+1)%q.length]))return true;
 return false;
}
function validMask(mask){
 if(!mapping(mask)||!validPolygon(mask.outer))return false;
 const holes=mask.holes===undefined?[]:mask.holes;
 if(!Array.isArray(holes)||holes.length>MAX_HOLES||!holes.every(validPolygon))return false;
 for(const h of holes)if(edgesTouch(h,mask.outer)||!h.every(p=>locate(p,mask.outer)===1))return false;
 for(let i=0;i<holes.length;i++)for(let j=i+1;j<holes.length;j++){
  if(edgesTouch(holes[i],holes[j])||holes[i].some(p=>locate(p,holes[j])>=0)||holes[j].some(p=>locate(p,holes[i])>=0))return false;
 }
 return true;
}
function pointInMask(p,mask){
 if(!validPoint(p)||!mapping(mask)||!Array.isArray(mask.outer)||locate(p,mask.outer)<0)return false;
 return !(mask.holes||[]).some(h=>locate(p,h)>=0);
}
function nearestVertex(poly,p,radius){
 if(!Array.isArray(poly)||!validPoint(p)||!num(radius)||radius<0)return -1;
 let best=-1,bestD=Infinity;
 poly.forEach((v,i)=>{const d=Math.hypot(v[0]-p[0],v[1]-p[1]);if(d<=radius&&d<bestD){best=i;bestD=d;}});
 return best;
}
const checked=poly=>validPolygon(poly)?poly:null;
function movePoint(poly,i,p){
 if(!Array.isArray(poly)||!Number.isInteger(i)||i<0||i>=poly.length||!validPoint(p))return null;
 return checked(poly.map((v,k)=>k===i?[p[0],p[1]]:[v[0],v[1]]));
}
// Inserts p after vertex i (between vertex i and the next one).
function insertPoint(poly,i,p){
 if(!Array.isArray(poly)||!Number.isInteger(i)||i<0||i>=poly.length||!validPoint(p))return null;
 const out=poly.map(v=>[v[0],v[1]]);out.splice(i+1,0,[p[0],p[1]]);return checked(out);
}
function removePoint(poly,i){
 if(!Array.isArray(poly)||!Number.isInteger(i)||i<0||i>=poly.length)return null;
 return checked(poly.filter((_,k)=>k!==i).map(v=>[v[0],v[1]]));
}
// Opaque references to images served by HA itself: never inline data, markup, other hosts or path tricks.
function validImageRef(r){
 return typeof r==='string'&&r.length<=200&&/^\/(?:local|api\/image\/serve)\/[A-Za-z0-9_-][A-Za-z0-9._\/-]*$/.test(r)&&!r.includes('..')&&!r.includes('//');
}
// Imported paths use even-odd filling, not polygon editing semantics. The
// source may have nested/disconnected rings or self-intersections. Validate
// numeric bounds, non-collinearity and resource use without changing geometry.
function validRegionRing(ring){
 if(!Array.isArray(ring)||ring.length<3||ring.length>MAX_RING_VERTICES||!ring.every(validPoint))return false;
 const a=ring[0],b=ring.find(p=>!same(p,a));
 return !!b&&ring.some(p=>cross(a,b,p)!==0);
}
function validRegion(region){
 if(!mapping(region)||region.fill_rule!=='evenodd')return false;
 const rings=region.rings;
 if(!Array.isArray(rings)||!rings.length||rings.length>MAX_REGION_RINGS)return false;
 let count=0;
 for(const ring of rings){
  if(!Array.isArray(ring)||(count+=ring.length)>MAX_REGION_SURFACE_VERTICES||!validRegionRing(ring))return false;
 }
 return true;
}
const validRegionId=id=>typeof id==='string'&&/^[A-Za-z][A-Za-z0-9_.:-]{0,63}$/.test(id)&&!own(Object.prototype,id)&&!FORBIDDEN.has(id);
function normalizeRegions(input,errors){
 const result={};
 if(!mapping(input)){errors.push('regions must be a mapping');return result;}
 const ids=Object.keys(input);
 if(ids.length>MAX_REGIONS){errors.push('too many imported regions');return result;}
 let count=0;
 for(const id of ids){
  const region=input[id];
  if(!validRegionId(id)||!validRegion(region)){errors.push('invalid imported region');continue;}
  count+=region.rings.reduce((n,r)=>n+r.length,0);
  if(count>MAX_REGION_SURFACE_VERTICES){errors.push('imported surface exceeds vertex limit');return {};}
  result[id]={fill_rule:'evenodd',rings:region.rings.map(r=>r.map(p=>[p[0],p[1]]))};
 }
 return result;
}
function normalizeRegionBindings(input,regions,zones,errors){
 const result={};
 if(!mapping(input)){errors.push('bindings must be a mapping');return result;}
 const ids=Object.keys(input);
 if(ids.length>MAX_REGIONS){errors.push('too many imported bindings');return result;}
 for(const id of ids){
  const target=input[id];
  if(!validRegionId(id)||!own(regions,id)){errors.push('binding for unknown region');continue;}
  if(typeof target!=='string'||FORBIDDEN.has(target)||!zones.has(target)){errors.push('binding for unknown target');continue;}
  result[id]=target;
 }
 return result;
}
// Fixed reference canvas; pan fractions select a position in the excess image area.
const validAlignment=a=>mapping(a)&&num(a.aspect_ratio)&&a.aspect_ratio>=1/MAX_DIMENSION&&a.aspect_ratio<=MAX_DIMENSION&&
 num(a.zoom)&&a.zoom>=1&&a.zoom<=8&&num(a.pan_x)&&a.pan_x>=0&&a.pan_x<=1&&num(a.pan_y)&&a.pan_y>=0&&a.pan_y<=1;
function imagePlacement(image,alignment){
 if(!mapping(image)||!Number.isInteger(image.width)||!Number.isInteger(image.height)||image.width<=0||image.height<=0||image.width>MAX_DIMENSION||image.height>MAX_DIMENSION||!validAlignment(alignment))return null;
 const relative=(image.width/image.height)/alignment.aspect_ratio;
 const width=Math.max(1,relative)*alignment.zoom,height=Math.max(1,1/relative)*alignment.zoom;
 return {width,height,left:width===1?0:-(width-1)*alignment.pan_x||0,top:height===1?0:-(height-1)*alignment.pan_y||0};
}
const copyMask=m=>({outer:m.outer.map(v=>[v[0],v[1]]),holes:(m.holes||[]).map(h=>h.map(v=>[v[0],v[1]]))});
function normalizeSurface(cfg,zoneIds){
 const errors=[],surface={image:null,markers:{},masks:{}};
 if(cfg===undefined||cfg===null)return {surface,errors};
 if(!mapping(cfg)){errors.push('surface must be a mapping');return {surface,errors};}
 const zones=new Set(zoneIds);
 if(cfg.image!==undefined&&cfg.image!==null){
  const i=cfg.image;
  if(mapping(i)&&validImageRef(i.ref)&&Number.isInteger(i.width)&&Number.isInteger(i.height)&&i.width>0&&i.height>0&&i.width<=MAX_DIMENSION&&i.height<=MAX_DIMENSION)surface.image={ref:i.ref,width:i.width,height:i.height};
  else errors.push('invalid image');
 }
 if(cfg.alignment!==undefined){
  if(validAlignment(cfg.alignment)){
   const {aspect_ratio,zoom,pan_x,pan_y}=cfg.alignment;surface.alignment={aspect_ratio,zoom,pan_x,pan_y};
  }else{errors.push('invalid image alignment');surface.image=null;}
 }
 const entries=v=>mapping(v)?Object.entries(v):(v===undefined?[]:(errors.push('expected a mapping'),[]));
 for(const [id,p] of entries(cfg.markers)){
  if(FORBIDDEN.has(id)||!zones.has(id)){errors.push('marker for unknown zone');continue;}
  if(!validPoint(p)){errors.push('invalid marker');continue;}
  surface.markers[id]=[p[0],p[1]];
 }
 for(const [id,list] of entries(cfg.masks)){
  if(FORBIDDEN.has(id)||!zones.has(id)){errors.push('mask for unknown zone');continue;}
  if(!Array.isArray(list)||list.length>MAX_MASKS||!list.every(validMask)){errors.push('invalid mask');continue;}
  surface.masks[id]=list.map(copyMask);
 }
 if(cfg.regions!==undefined)surface.regions=normalizeRegions(cfg.regions,errors);
 if(cfg.bindings!==undefined)surface.bindings=normalizeRegionBindings(cfg.bindings,surface.regions||{},zones,errors);
 return {surface,errors};
}
// zonesBySurface: {surfaceKey: [zone ids]} from the runtime registry. Surfaces unknown to the registry are listed in
// `unknown` and left out of the result; the caller decides whether to keep the stored data (a removed floor may return).
function normalizeLayout(layout,zonesBySurface){
 const errors=[],unknown=[],out={geometry_version:GEOMETRY_VERSION,surfaces:{}};
 if(layout===undefined||layout===null)return {layout:out,errors,unknown};
 if(!mapping(layout)||layout.geometry_version!==GEOMETRY_VERSION){errors.push('unsupported geometry_version');return {layout:out,errors,unknown};}
 if(layout.surfaces!==undefined&&!mapping(layout.surfaces)){errors.push('surfaces must be a mapping');return {layout:out,errors,unknown};}
 for(const [key,cfg] of Object.entries(layout.surfaces||{})){
  if(FORBIDDEN.has(key)){errors.push('forbidden surface key');continue;}
  if(!own(zonesBySurface||{},key)){unknown.push(key);continue;}
  const r=normalizeSurface(cfg,zonesBySurface[key]);
  errors.push(...r.errors);out.surfaces[key]=r.surface;
 }
 return {layout:out,errors,unknown};
}
const api={GEOMETRY_VERSION,MAX_VERTICES,MAX_HOLES,MAX_MASKS,MAX_REGIONS,MAX_REGION_RINGS,MAX_RING_VERTICES,MAX_REGION_SURFACE_VERTICES,validRegionId,validRegion,validPoint,pointerToNormalized,validPolygon,validMask,pointInMask,nearestVertex,movePoint,insertPoint,removePoint,validImageRef,imagePlacement,normalizeSurface,normalizeLayout};
if(typeof module==='object'&&module.exports)module.exports=api;else root.SmartHomeClimateGeometry=api;
})(typeof globalThis!=='undefined'?globalThis:this);
