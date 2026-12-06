// Climate Lab visual editor: pure state machine over the geometry layout (#122). No DOM, no HA, no network.
// The state keeps the stored layout (`raw`, including data for zones the registry no longer knows) and derives the
// normalized view from it. Every edit is validated with climate-geometry.js before it is applied; a rejected action
// returns the previous state with `error` set. Undo/redo cover committed edits only, never half-drawn drafts.
(function(root){
'use strict';
const G=(typeof module==='object'&&module.exports)?require('./climate-geometry.js'):root.SmartHomeClimateGeometry;
const P=(typeof module==='object'&&module.exports)?require('./climate-svg-import.js'):root.SmartHomeClimateSvgImport;
const MAX_HISTORY=100;
const clone=v=>JSON.parse(JSON.stringify(v));
const own=(o,k)=>Object.prototype.hasOwnProperty.call(o,k);
function retainedList(raw,zones){
 const out=[];
 for(const [key,s] of Object.entries(raw.surfaces)){
  if(!own(zones,key)){out.push(key);continue;}
  const known=new Set(zones[key]);
  for(const part of ['markers','masks'])for(const id of Object.keys((s&&s[part])||{}))if(!known.has(id)&&!out.includes(key+':'+id))out.push(key+':'+id);
 }
 return out;
}
function make(state,patch){
 const next={...state,...patch};
 next.retained=retainedList(next.raw,next.zones);
 return next;
}
function create(stored,zonesBySurface){
 const zones=clone(zonesBySurface||{});
 let raw={geometry_version:G.GEOMETRY_VERSION,surfaces:{}};
 if(stored&&typeof stored==='object'&&stored.geometry_version===G.GEOMETRY_VERSION&&stored.surfaces&&typeof stored.surfaces==='object')raw=clone(stored);
 return make({raw,saved:clone(raw),zones,past:[],future:[],draft:null,error:null},{});
}
const toGeometry=s=>G.normalizeLayout(s.raw,s.zones).layout;
const toStored=s=>clone(s.raw);
const isDirty=s=>JSON.stringify(s.raw)!==JSON.stringify(s.saved);
const fail=(s,code)=>({...s,error:code});
function commit(s,raw,extra){
 const past=[...s.past,s.raw].slice(-MAX_HISTORY);
 return make(s,{raw,past,future:[],error:null,...extra});
}
function surfaceOf(s,key){return own(s.zones,key)?null:'unknown_surface';}
function checkZone(s,surface,zone){
 if(surfaceOf(s,surface))return 'unknown_surface';
 return s.zones[surface].includes(zone)?null:'unknown_zone';
}
function rawSurface(raw,key){
 if(!raw.surfaces[key]||typeof raw.surfaces[key]!=='object')raw.surfaces[key]={};
 return raw.surfaces[key];
}
function maskList(s,surface,zone){return (G.normalizeSurface(s.raw.surfaces[surface],s.zones[surface]).surface.masks[zone]||[]).map(m=>clone(m));}
function writeMasks(raw,surface,zone,list){
 const sf=rawSurface(raw,surface);sf.masks=sf.masks&&typeof sf.masks==='object'?sf.masks:{};
 if(list.length)sf.masks[zone]=list;else delete sf.masks[zone];
}
function regionsOf(s,surface){return own(s.zones,surface)?(G.normalizeSurface(s.raw.surfaces[surface],s.zones[surface]).surface.regions||{}):{};}
// Imported regions of a surface for the editor list: id, ring and vertex counts and the bound target (or null).
function listRegions(s,surface){
 if(!own(s.zones,surface))return [];
 const n=G.normalizeSurface(s.raw.surfaces[surface],s.zones[surface]).surface,b=n.bindings||{};
 return Object.entries(n.regions||{}).map(([id,r])=>({id,rings:r.rings.length,vertices:r.rings.reduce((t,x)=>t+x.length,0),target:own(b,id)?b[id]:null}));
}
const ACTIONS={
 set_image(s,a){
  if(surfaceOf(s,a.surface))return fail(s,'unknown_surface');
  const r=G.normalizeSurface({image:a.image},[]);
  if(r.errors.length||!r.surface.image)return fail(s,'invalid_image');
  // The regions were validated against the current image's aspect ratio: a replacement must keep it (same 1% tolerance).
  const cur=G.normalizeSurface(s.raw.surfaces[a.surface],s.zones[a.surface]).surface;
  if(cur.image&&cur.regions&&Object.keys(cur.regions).length&&!P.aspectMatches({view:{width:cur.image.width,height:cur.image.height}},r.surface.image))return fail(s,'aspect_mismatch');
  const raw=clone(s.raw);rawSurface(raw,a.surface).image=r.surface.image;return commit(s,raw);
 },
 clear_image(s,a){
  if(surfaceOf(s,a.surface))return fail(s,'unknown_surface');
  // Regions are normalized against this image's aspect ratio: clearing it and adding another would stretch them.
  const cur=G.normalizeSurface(s.raw.surfaces[a.surface],s.zones[a.surface]).surface;
  if(cur.image&&cur.regions&&Object.keys(cur.regions).length)return fail(s,'image_in_use');
  const raw=clone(s.raw);delete rawSurface(raw,a.surface).image;return commit(s,raw);
 },
 place_marker(s,a){
  const bad=checkZone(s,a.surface,a.zone);if(bad)return fail(s,bad);
  if(!G.validPoint(a.point))return fail(s,'invalid_point');
  const raw=clone(s.raw),sf=rawSurface(raw,a.surface);sf.markers=sf.markers&&typeof sf.markers==='object'?sf.markers:{};
  sf.markers[a.zone]=[a.point[0],a.point[1]];return commit(s,raw);
 },
 remove_marker(s,a){
  const bad=checkZone(s,a.surface,a.zone);if(bad)return fail(s,bad);
  const raw=clone(s.raw),sf=rawSurface(raw,a.surface);if(sf.markers)delete sf.markers[a.zone];return commit(s,raw);
 },
 begin_mask(s,a){
  const bad=checkZone(s,a.surface,a.zone);if(bad)return fail(s,bad);
  return {...s,error:null,draft:{kind:'mask',surface:a.surface,zone:a.zone,points:[]}};
 },
 begin_hole(s,a){
  const bad=checkZone(s,a.surface,a.zone);if(bad)return fail(s,bad);
  if(!Number.isInteger(a.mask)||!maskList(s,a.surface,a.zone)[a.mask])return fail(s,'unknown_mask');
  return {...s,error:null,draft:{kind:'hole',surface:a.surface,zone:a.zone,mask:a.mask,points:[]}};
 },
 add_vertex(s,a){
  if(!s.draft)return fail(s,'no_draft');
  if(!G.validPoint(a.point))return fail(s,'invalid_point');
  if(s.draft.points.some(p=>p[0]===a.point[0]&&p[1]===a.point[1]))return fail(s,'duplicate_vertex');
  if(s.draft.points.length>=G.MAX_VERTICES)return fail(s,'too_many_vertices');
  return {...s,error:null,draft:{...s.draft,points:[...s.draft.points,[a.point[0],a.point[1]]]}};
 },
 undo_vertex(s){
  if(!s.draft)return fail(s,'no_draft');
  return {...s,error:null,draft:{...s.draft,points:s.draft.points.slice(0,-1)}};
 },
 cancel_draft(s){return {...s,error:null,draft:null};},
 finish_draft(s){
  const d=s.draft;if(!d)return fail(s,'no_draft');
  if(!G.validPolygon(d.points))return fail(s,'invalid_polygon');
  const list=maskList(s,d.surface,d.zone);
  if(d.kind==='mask'){list.push({outer:d.points,holes:[]});if(list.length>G.MAX_MASKS)return fail(s,'too_many_masks');}
  else{
   const m=list[d.mask];if(!m)return fail(s,'unknown_mask');
   m.holes.push(d.points);if(!G.validMask(m))return fail(s,'invalid_mask');
  }
  const raw=clone(s.raw);writeMasks(raw,d.surface,d.zone,list);return commit(s,raw,{draft:null});
 },
 move_vertex(s,a){
  const bad=checkZone(s,a.surface,a.zone);if(bad)return fail(s,bad);
  const list=maskList(s,a.surface,a.zone),m=Number.isInteger(a.mask)?list[a.mask]:null;
  if(!m)return fail(s,'unknown_mask');
  const ring=a.ring==='outer'?m.outer:(Number.isInteger(a.ring)?m.holes[a.ring]:null);
  if(!ring||!Number.isInteger(a.vertex)||a.vertex<0||a.vertex>=ring.length)return fail(s,'invalid_vertex');
  if(!G.validPoint(a.point))return fail(s,'invalid_point');
  ring[a.vertex]=[a.point[0],a.point[1]];
  if(!G.validMask(m))return fail(s,'invalid_mask');
  const raw=clone(s.raw);writeMasks(raw,a.surface,a.zone,list);return commit(s,raw);
 },
 delete_mask(s,a){
  const bad=checkZone(s,a.surface,a.zone);if(bad)return fail(s,bad);
  const list=maskList(s,a.surface,a.zone);
  if(!Number.isInteger(a.mask)||!list[a.mask])return fail(s,'unknown_mask');
  list.splice(a.mask,1);const raw=clone(s.raw);writeMasks(raw,a.surface,a.zone,list);return commit(s,raw);
 },
 import_regions(s,a){
  if(surfaceOf(s,a.surface))return fail(s,'unknown_surface');
  const r=P.parse(a.svg);
  if(r.errors.length)return fail(s,'import_'+r.errors[0].code);
  const cur=G.normalizeSurface(s.raw.surfaces[a.surface],s.zones[a.surface]).surface;
  if(!cur.image)return fail(s,'image_required');
  if(!P.aspectMatches(r,cur.image))return fail(s,'aspect_mismatch');
  const chk=G.normalizeSurface({regions:r.regions},[]);
  if(chk.errors.length)return fail(s,'invalid_import');
  const raw=clone(s.raw);rawSurface(raw,a.surface).regions=chk.surface.regions;return commit(s,raw);
 },
 bind_region(s,a){
  if(surfaceOf(s,a.surface))return fail(s,'unknown_surface');
  if(!regionsOf(s,a.surface)[a.region])return fail(s,'unknown_region');
  if(!s.zones[a.surface].includes(a.target))return fail(s,'unknown_zone');
  const raw=clone(s.raw),sf=rawSurface(raw,a.surface);sf.bindings=sf.bindings&&typeof sf.bindings==='object'?sf.bindings:{};
  sf.bindings[a.region]=a.target;return commit(s,raw);
 },
 unbind_region(s,a){
  if(surfaceOf(s,a.surface))return fail(s,'unknown_surface');
  const b=s.raw.surfaces[a.surface]&&s.raw.surfaces[a.surface].bindings;
  if(!b||!own(b,a.region))return fail(s,'not_bound');
  const raw=clone(s.raw);delete raw.surfaces[a.surface].bindings[a.region];return commit(s,raw);
 },
 remove_region(s,a){
  if(surfaceOf(s,a.surface))return fail(s,'unknown_surface');
  if(!regionsOf(s,a.surface)[a.region])return fail(s,'unknown_region');
  const raw=clone(s.raw),sf=raw.surfaces[a.surface];delete sf.regions[a.region];if(sf.bindings)delete sf.bindings[a.region];return commit(s,raw);
 },
 undo(s){
  if(!s.past.length)return fail(s,'nothing_to_undo');
  return make(s,{raw:s.past[s.past.length-1],past:s.past.slice(0,-1),future:[s.raw,...s.future],draft:null,error:null});
 },
 redo(s){
  if(!s.future.length)return fail(s,'nothing_to_redo');
  return make(s,{raw:s.future[0],past:[...s.past,s.raw],future:s.future.slice(1),draft:null,error:null});
 },
 saved(s){return make(s,{saved:clone(s.raw),error:null});},
 registry(s,a){return make(s,{zones:clone(a.zonesBySurface||{}),draft:null,error:null});}
};
function reduce(state,action){
 const fn=action&&own(ACTIONS,action.type)?ACTIONS[action.type]:null;
 return fn?fn(state,action):fail(state,'unknown_action');
}
const api={MAX_HISTORY,create,reduce,toGeometry,toStored,isDirty,listRegions};
if(typeof module==='object'&&module.exports)module.exports=api;else root.SmartHomeClimateEditor=api;
})(typeof globalThis!=='undefined'?globalThis:this);
