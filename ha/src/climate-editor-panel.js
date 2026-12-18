// Climate Lab editor panel model (#32, #33): everything a visual editor needs between the state reducer and the DOM.
// Pure functions, no DOM, no Home Assistant, no network. A host keeps one `model` ({state, ui, status}), calls
// `dispatch(model, intent)` for every user action, and renders `view(model)` and `previewPaths(model)`. Nothing here
// builds markup: messages are plain text and preview paths are made only from validated numbers and the letters M, L, Z.
(function(root){
'use strict';
const E=(typeof module==='object'&&module.exports)?require('./climate-editor.js'):root.SmartHomeClimateEditor;
const G=(typeof module==='object'&&module.exports)?require('./climate-geometry.js'):root.SmartHomeClimateGeometry;
const P=(typeof module==='object'&&module.exports)?require('./climate-svg-import.js'):root.SmartHomeClimateSvgImport;
const VIEWBOX='0 0 1 1';
const OPACITY=0.34;
const MAX_DETAILS=5;
const own=(o,k)=>Object.prototype.hasOwnProperty.call(o,k);
const clean=v=>String(v===undefined||v===null?'':v).replace(/[^A-Za-z0-9:_-]/g,'').slice(0,20);

const MESSAGES={
 unknown_surface:'Unknown floor or overview.',
 unknown_zone:'Unknown room or floor target.',
 unknown_region:'Unknown region.',
 unknown_mask:'Unknown mask.',
 invalid_image:'The image is not valid: use a local Home Assistant image with known width and height.',
 invalid_point:'The point is outside the image.',
 invalid_polygon:'The polygon is not valid.',
 invalid_mask:'The mask is not valid.',
 invalid_vertex:'Unknown vertex.',
 invalid_import:'The imported regions are not valid.',
 aspect_mismatch:'The aspect ratio does not match the surface image.',
 image_in_use:'Remove the regions before clearing the image: they are shaped to its aspect ratio.',
 reference_required:'These regions have no known reference canvas: import the mask file again before setting an image.',
 no_reference:'Import a mask file first: its viewBox fixes the reference canvas the image is aligned to.',
 invalid_alignment:'The alignment is not valid: zoom is 1 to 8, pan is 0 to 1.',
 not_bound:'The region is not bound to a target.',
 no_draft:'There is no polygon being drawn.',
 duplicate_vertex:'That point is already part of the polygon.',
 too_many_vertices:'The polygon has too many vertices.',
 too_many_masks:'There are too many masks on this target.',
 nothing_to_undo:'Nothing to undo.',
 nothing_to_redo:'Nothing to redo.',
 unknown_action:'Unknown action.',
 no_surface:'Choose a floor or overview first.',
 no_region_selected:'Select a region first.',
 // SVG import (climate-svg-import.js); the reducer prefixes these with "import_"
 duplicate_id:'Two paths use the same id.',
 invalid_id:'A path id is not allowed: start with a letter, then letters, digits and _ . : - (64 characters at most).',
 invalid_viewbox:'The SVG needs a valid viewBox.',
 malformed_markup:'The file is not well-formed SVG.',
 missing_id:'Every mask path needs an id.',
 no_regions:'The file contains no mask paths.',
 not_svg:'The file is not an SVG.',
 too_large:'The file is too large (1 MiB at most).',
 too_many_regions:'The file has too many regions.',
 unsupported_attribute:'The file uses an attribute that is not supported.',
 unsupported_doctype:'A DOCTYPE or entity declaration is not allowed.',
 unsupported_element:'The file contains an element that is not supported; only paths, groups and titles are read.',
 unsupported_fill_rule:'Only the even-odd fill rule is supported.',
 unsupported_markup:'The file contains markup that is not supported.',
 unsupported_transform:'Transforms are not supported.',
 degenerate_ring:'A ring has fewer than three distinct, non-collinear points.',
 malformed_path:'A path could not be read.',
 out_of_view:'A path point lies outside the viewBox.',
 too_many_rings:'A path has too many rings.',
 too_many_vertices_import:'The file has too many vertices.',
 unsupported_command:'Unsupported path command. Only absolute M, L, H, V and Z are supported.'
};
// A plain-text message for a reducer or import code. Unknown codes never echo arbitrary text.
function describeError(code,detail){
 const key=typeof code==='string'&&code.startsWith('import_')?code.slice(7):code;
 const imported=typeof code==='string'&&code.startsWith('import_');
 const k=imported&&key==='too_many_vertices'?'too_many_vertices_import':key;
 if(typeof k==='string'&&own(MESSAGES,k)){
  if(k==='unsupported_command'&&clean(detail))return 'Unsupported path command "'+clean(detail)+'". Only absolute M, L, H, V and Z are supported.';
  return MESSAGES[k];
 }
 const safe=typeof code==='string'&&/^[a-z][a-z0-9_]{0,39}$/.test(code)?code:'unexpected error';
 return 'Something went wrong ('+safe+').';
}

const ok=text=>({ok:true,code:null,text,details:[]});
const bad=(code,text,details)=>({ok:false,code,text:text||describeError(code),details:details||[]});
const refuse=(m,code,details,text)=>({...m,status:bad(code,text,details)});
function sync(m){
 const zones=m.state.zones,surface=m.ui.surface&&own(zones,m.ui.surface)?m.ui.surface:null;
 const ids=surface?E.listRegions(m.state,surface).map(r=>r.id):[];
 const pick=v=>(surface&&ids.includes(v)?v:null);
 return {...m,ui:{surface,selected:pick(m.ui.selected),hover:pick(m.ui.hover)}};
}
function accept(m,patch,text){return sync({...m,...patch,status:ok(text)});}
function viaEditor(m,action,text){
 const next=E.reduce(m.state,action);
 if(next.error)return refuse(m,next.error);
 return accept(m,{state:next},typeof text==='function'?text(next):text);
}
const needSurface=m=>(m.ui.surface?null:'no_surface');
const needRegion=m=>needSurface(m)||(m.ui.selected?null:'no_region_selected');
const count=(n,one,many)=>n+' '+(n===1?one:many);

const INTENTS={
 draw(m,i){
  const kinds=['place_marker','remove_marker','begin_mask','begin_hole','add_vertex','undo_vertex','finish_draft','cancel_draft','delete_mask'];
  if(!m.ui.surface||i.action?.surface!==m.ui.surface||!kinds.includes(i.action.type))return refuse(m,'unknown_action');
  return viaEditor(m,i.action,next=>next.draft?'Tap preview to add points.':'Preview updated.');
 },
 select_surface(m,i){
  if(typeof i.surface!=='string'||!own(m.state.zones,i.surface))return refuse(m,'unknown_surface');
  return accept(m,{ui:{surface:i.surface,selected:null,hover:null}},'Selected '+i.surface+'.');
 },
 select_region(m,i){
  const missing=needSurface(m);if(missing)return refuse(m,missing);
  if(!E.listRegions(m.state,m.ui.surface).some(r=>r.id===i.region))return refuse(m,'unknown_region');
  return accept(m,{ui:{...m.ui,selected:i.region}},'Selected '+i.region+'.');
 },
 hover_region(m,i){
  const known=m.ui.surface&&E.listRegions(m.state,m.ui.surface).some(r=>r.id===i.region);
  return {...m,ui:{...m.ui,hover:known?i.region:null}};
 },
 clear_selection(m){return {...m,ui:{...m.ui,selected:null,hover:null}};},
 import_svg(m,i){
  const bad_=needSurface(m);if(bad_)return refuse(m,bad_);
  const action={type:'import_regions',surface:m.ui.surface,svg:i.svg};
  const next=E.reduce(m.state,action);
  if(next.error){
   // Name every problem the parser found (bounded), not just the first one. Nothing was changed.
   const found=typeof i.svg==='string'&&next.error.startsWith('import_')?P.parse(i.svg).errors:[];
   const details=found.slice(0,MAX_DETAILS).map(e=>({code:e.code,text:describeError(e.code,e.detail)}));
   const first=found.length?describeError(found[0].code,found[0].detail):describeError(next.error);
   return refuse(m,next.error,details,first+(found.length>1?' '+found.length+' problems found.':''));
  }
  return accept(m,{state:next},'Imported '+count(E.listRegions(next,m.ui.surface).length,'region','regions')+'.');
 },
 set_alignment(m,i){
  const bad_=needSurface(m);if(bad_)return refuse(m,bad_);
  return viaEditor(m,{type:'set_alignment',surface:m.ui.surface,zoom:i.zoom,pan_x:i.pan_x,pan_y:i.pan_y},'Alignment set.');
 },
 clear_image(m){
  if(!m.ui.surface)return refuse(m,'no_surface');
  return viaEditor(m,{type:'clear_image',surface:m.ui.surface},'Background cleared.');
 },
 set_image(m,i){
  const bad_=needSurface(m);if(bad_)return refuse(m,bad_);
  return viaEditor(m,{type:'set_image',surface:m.ui.surface,image:i.image},'Image set.');
 },
 assign(m,i){
  const bad_=needRegion(m);if(bad_)return refuse(m,bad_);
  const region=m.ui.selected;
  return viaEditor(m,{type:'bind_region',surface:m.ui.surface,region,target:i.target},'Bound '+region+' to '+clean(i.target)+'.');
 },
 unassign(m){
  const bad_=needRegion(m);if(bad_)return refuse(m,bad_);
  const region=m.ui.selected;
  return viaEditor(m,{type:'unbind_region',surface:m.ui.surface,region},'Unbound '+region+'.');
 },
 remove_region(m){
  const bad_=needRegion(m);if(bad_)return refuse(m,bad_);
  const region=m.ui.selected;
  return viaEditor(m,{type:'remove_region',surface:m.ui.surface,region},'Removed '+region+'.');
 },
 undo(m){return viaEditor(m,{type:'undo'},'Undone.');},
 redo(m){return viaEditor(m,{type:'redo'},'Redone.');},
 mark_saved(m){return viaEditor(m,{type:'saved'},'Saved.');},
 registry(m,i){return viaEditor(m,{type:'registry',zonesBySurface:i.zonesBySurface},'Registry updated.');}
};

function create(stored,zonesBySurface){
 return {state:E.create(stored,zonesBySurface),ui:{surface:null,selected:null,hover:null},status:ok('Ready.')};
}
function dispatch(model,intent){
 const fn=intent&&typeof intent==='object'&&own(INTENTS,intent.type)?INTENTS[intent.type]:null;
 return fn?fn(model,intent):refuse(model,'unknown_action');
}

// The panel: everything the DOM layer shows, as plain data.
function view(model){
 const {state,ui}=model;
 const regions=ui.surface?E.listRegions(state,ui.surface):[];
 const ids=new Set(regions.map(r=>r.id));
 const rows=regions.map(r=>{
  const bound=r.target!==null;
  return {id:r.id,rings:r.rings,vertices:r.vertices,bound,target:r.target,selected:r.id===ui.selected,highlighted:r.id===ui.hover,
   label:r.id+': '+count(r.rings,'ring','rings')+', '+count(r.vertices,'vertex','vertices')+', '+(bound?'bound to '+r.target:'not bound')};
 });
 const selected=rows.find(r=>r.selected)||null;
 const raw=ui.surface&&state.raw.surfaces[ui.surface]&&state.raw.surfaces[ui.surface].bindings;
 const orphans=raw&&typeof raw==='object'?Object.keys(raw).filter(id=>!ids.has(id)&&typeof raw[id]==='string').map(id=>({region:id,target:raw[id]})):[];
 const dirty=E.isDirty(state);
 const norm=ui.surface?G.normalizeSurface(state.raw.surfaces[ui.surface],state.zones[ui.surface]).surface:null;
 const alignment=norm&&norm.alignment?{...norm.alignment}:null;
 // Background image rectangle as fractions of the reference canvas, from the shared runtime helper.
 const placement=alignment&&norm.image?G.imagePlacement(norm.image,alignment):null;
 const background=placement?{ref:norm.image.ref,left:placement.left,top:placement.top,width:placement.width,height:placement.height}:null;
 return {
  surface:ui.surface,
  surfaces:Object.keys(state.zones).map(id=>({id,selected:id===ui.surface,regions:E.listRegions(state,id).length})),
  rows,orphans,alignment,background,
  targets:ui.surface?state.zones[ui.surface].map(id=>({id,uses:rows.filter(r=>r.target===id).length,current:!!selected&&selected.target===id})):[],
  retained:state.retained.slice(),
  dirty,
  can:{import:!!ui.surface,align:!!alignment,assign:!!selected,unassign:!!selected&&selected.bound,remove:!!selected,
   undo:state.past.length>0,redo:state.future.length>0,save:dirty},
  status:model.status
 };
}

// Lossless: the shortest decimal (or exponent form, valid in SVG path data) that parses back to the same number.
const num=v=>String(v);
// Render-ready paths of the current surface in the unit square (use viewBox VIEWBOX and preserveAspectRatio "none"
// over the image). Built only from validated numbers; the host sets fill-rule and opacity from the returned fields.
function previewPaths(model){
 const {state,ui}=model;
 if(!ui.surface)return [];
 const surface=E.toGeometry(state).surfaces[ui.surface];
 if(!surface||!surface.regions)return [];
 const bindings=surface.bindings||{};
 return Object.entries(surface.regions).map(([id,r])=>{
  const d=r.rings.map(ring=>ring.map((p,k)=>(k===0?'M':'L')+num(p[0])+' '+num(p[1])).join(' ')+' Z').join(' ');
  const target=own(bindings,id)?bindings[id]:null,selected=id===ui.selected,highlighted=id===ui.hover;
  return {id,d,fillRule:'evenodd',opacity:OPACITY,selected,highlighted,bound:target!==null,target,
   state:selected?'selected':highlighted?'highlighted':target!==null?'bound':'unbound'};
 });
}
const toStored=model=>E.toStored(model.state);

const api={VIEWBOX,OPACITY,describeError,create,dispatch,view,previewPaths,toStored};
if(typeof module==='object'&&module.exports)module.exports=api;else root.SmartHomeClimateEditorPanel=api;
})(typeof globalThis!=='undefined'?globalThis:this);
