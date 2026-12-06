const {test}=require('node:test');
const assert=require('node:assert/strict');
const e=require('../src/climate-editor.js');
const g=require('../src/climate-geometry.js');
const plain=v=>JSON.parse(JSON.stringify(v));
const zones={overview:['ha:f1'],'ha:f1':['room_a','room_b']};
const img={ref:'/local/x/plan.png',width:800,height:600};
const sq=(x,y,s)=>[[x,y],[x+s,y],[x+s,y+s],[x,y+s]];
const run=(s,...actions)=>actions.reduce((st,a)=>e.reduce(st,a),s);
const fresh=()=>e.create(undefined,zones);
const draw=(s,surface,zone,poly)=>run(s,{type:'begin_mask',surface,zone},...poly.map(point=>({type:'add_vertex',point})),{type:'finish_draft'});

test('a new editor is clean, empty and versioned',()=>{
 const s=fresh();
 assert.deepEqual(e.toGeometry(s),{geometry_version:1,surfaces:{}});
 assert.equal(e.isDirty(s),false);assert.equal(s.error,null);assert.equal(s.draft,null);
});
test('existing geometry is normalized on load and stays clean',()=>{
 const s=e.create({geometry_version:1,surfaces:{'ha:f1':{markers:{room_a:[0,1],ghost:[0.5,0.5]}}}},zones);
 assert.deepEqual(e.toGeometry(s).surfaces['ha:f1'].markers,{room_a:[0,1]});
 assert.equal(e.isDirty(s),false);
});
test('image and marker edits validate input and mark the editor dirty',()=>{
 let s=run(fresh(),{type:'set_image',surface:'ha:f1',image:img},{type:'place_marker',surface:'ha:f1',zone:'room_a',point:[0,0]});
 assert.deepEqual(e.toGeometry(s).surfaces['ha:f1'].image,img);
 assert.deepEqual(e.toGeometry(s).surfaces['ha:f1'].markers.room_a,[0,0],'zero is a real position');
 assert.equal(e.isDirty(s),true);
 const bad=e.reduce(s,{type:'set_image',surface:'ha:f1',image:{ref:'data:image/png;base64,AA',width:1,height:1}});
 assert.equal(bad.error,'invalid_image');assert.deepEqual(e.toGeometry(bad),e.toGeometry(s));
 assert.equal(e.reduce(s,{type:'place_marker',surface:'ha:f1',zone:'nope',point:[0.5,0.5]}).error,'unknown_zone');
 assert.equal(e.reduce(s,{type:'place_marker',surface:'nope',zone:'room_a',point:[0.5,0.5]}).error,'unknown_surface');
 assert.equal(e.reduce(s,{type:'place_marker',surface:'ha:f1',zone:'room_a',point:[1.5,0]}).error,'invalid_point');
 s=e.reduce(s,{type:'remove_marker',surface:'ha:f1',zone:'room_a'});
 assert.deepEqual(e.toGeometry(s).surfaces['ha:f1'].markers,{});
 assert.equal(e.reduce(s,{type:'bogus'}).error,'unknown_action');
});
test('the overview accepts floor keys and area ids only from the registry map',()=>{
 let s=run(fresh(),{type:'place_marker',surface:'overview',zone:'ha:f1',point:[0.5,0.5]});
 assert.deepEqual(e.toGeometry(s).surfaces.overview.markers['ha:f1'],[0.5,0.5]);
 assert.equal(e.reduce(s,{type:'place_marker',surface:'overview',zone:'room_a',point:[0.5,0.5]}).error,'unknown_zone');
});
test('drawing a mask: vertices accumulate, finish validates and commits, cancel discards',()=>{
 let s=run(fresh(),{type:'begin_mask',surface:'ha:f1',zone:'room_a'});
 assert.equal(s.draft.points.length,0);
 s=run(s,{type:'add_vertex',point:[0.1,0.1]},{type:'add_vertex',point:[0.5,0.1]});
 assert.equal(e.reduce(s,{type:'finish_draft'}).error,'invalid_polygon');
 assert.notEqual(e.reduce(s,{type:'finish_draft'}).draft,null,'draft kept so the user can continue');
 assert.equal(e.reduce(s,{type:'add_vertex',point:[0.5,0.1]}).error,'duplicate_vertex');
 s=run(s,{type:'add_vertex',point:[0.5,0.5]},{type:'finish_draft'});
 assert.equal(s.draft,null);assert.equal(s.error,null);
 assert.deepEqual(e.toGeometry(s).surfaces['ha:f1'].masks.room_a,[{outer:[[0.1,0.1],[0.5,0.1],[0.5,0.5]],holes:[]}]);
 const c=run(fresh(),{type:'begin_mask',surface:'ha:f1',zone:'room_a'},{type:'add_vertex',point:[0.1,0.1]},{type:'cancel_draft'});
 assert.equal(c.draft,null);assert.equal(e.isDirty(c),false);
 assert.equal(e.reduce(fresh(),{type:'add_vertex',point:[0.1,0.1]}).error,'no_draft');
 assert.equal(e.reduce(s,{type:'begin_mask',surface:'ha:f1',zone:'room_a'}).draft.surface,'ha:f1','several polygons per zone are allowed');
});
test('undo_vertex removes the last draft vertex only',()=>{
 let s=run(fresh(),{type:'begin_mask',surface:'ha:f1',zone:'room_a'},{type:'add_vertex',point:[0.1,0.1]},{type:'add_vertex',point:[0.2,0.2]},{type:'undo_vertex'});
 assert.deepEqual(s.draft.points,[[0.1,0.1]]);
 assert.equal(e.reduce(fresh(),{type:'undo_vertex'}).error,'no_draft');
});
test('holes are drawn inside an existing mask and rejected when they are not',()=>{
 let s=draw(fresh(),'ha:f1','room_a',sq(0.1,0.1,0.8));
 const hole=(poly)=>run(s,{type:'begin_hole',surface:'ha:f1',zone:'room_a',mask:0},...poly.map(point=>({type:'add_vertex',point})),{type:'finish_draft'});
 assert.deepEqual(e.toGeometry(hole(sq(0.3,0.3,0.2))).surfaces['ha:f1'].masks.room_a[0].holes,[sq(0.3,0.3,0.2)]);
 const out=hole(sq(0.85,0.85,0.1));assert.equal(out.error,'invalid_mask');assert.notEqual(out.draft,null);
 assert.equal(e.reduce(s,{type:'begin_hole',surface:'ha:f1',zone:'room_a',mask:3}).error,'unknown_mask');
});
test('vertices can be moved only to positions that keep the mask valid; masks can be deleted',()=>{
 let s=draw(fresh(),'ha:f1','room_a',sq(0.1,0.1,0.4));
 const mv=(i,p)=>e.reduce(s,{type:'move_vertex',surface:'ha:f1',zone:'room_a',mask:0,ring:'outer',vertex:i,point:p});
 assert.deepEqual(e.toGeometry(mv(2,[0.9,0.9])).surfaces['ha:f1'].masks.room_a[0].outer[2],[0.9,0.9]);
 assert.equal(mv(2,[0.1,0.1]).error,'invalid_mask');
 assert.equal(mv(9,[0.5,0.5]).error,'invalid_vertex');
 s=e.reduce(s,{type:'delete_mask',surface:'ha:f1',zone:'room_a',mask:0});
 assert.deepEqual(e.toGeometry(s).surfaces['ha:f1'].masks,{});
 assert.equal(e.reduce(s,{type:'delete_mask',surface:'ha:f1',zone:'room_a',mask:0}).error,'unknown_mask');
});
test('undo and redo walk the committed edits, never half-drawn drafts; a new edit clears redo',()=>{
 let s=run(fresh(),{type:'place_marker',surface:'ha:f1',zone:'room_a',point:[0.2,0.2]},{type:'place_marker',surface:'ha:f1',zone:'room_b',point:[0.4,0.4]});
 s=e.reduce(s,{type:'undo'});
 assert.deepEqual(Object.keys(e.toGeometry(s).surfaces['ha:f1'].markers),['room_a']);
 s=e.reduce(s,{type:'redo'});
 assert.deepEqual(Object.keys(e.toGeometry(s).surfaces['ha:f1'].markers),['room_a','room_b']);
 s=run(s,{type:'undo'},{type:'undo'});assert.equal(e.isDirty(s),false);
 assert.equal(e.reduce(s,{type:'undo'}).error,'nothing_to_undo');
 s=run(s,{type:'redo'},{type:'place_marker',surface:'ha:f1',zone:'room_b',point:[0.9,0.9]});
 assert.equal(e.reduce(s,{type:'redo'}).error,'nothing_to_redo');
 const d=run(fresh(),{type:'begin_mask',surface:'ha:f1',zone:'room_a'},{type:'add_vertex',point:[0.1,0.1]});
 assert.equal(e.reduce(d,{type:'undo'}).error,'nothing_to_undo');
});
test('history is bounded and reducers never mutate their input',()=>{
 let s=fresh();const frozen=plain(s);
 e.reduce(s,{type:'place_marker',surface:'ha:f1',zone:'room_a',point:[0.2,0.2]});
 assert.deepEqual(plain(s),frozen);
 for(let i=0;i<e.MAX_HISTORY+20;i++)s=e.reduce(s,{type:'place_marker',surface:'ha:f1',zone:'room_a',point:[(i%100)/100,0.5]});
 assert.equal(s.past.length,e.MAX_HISTORY);
});
test('saving marks the editor clean at the saved geometry; a registry change re-normalizes and keeps unknown data aside',()=>{
 let s=run(fresh(),{type:'place_marker',surface:'ha:f1',zone:'room_a',point:[0.2,0.2]});
 s=e.reduce(s,{type:'saved'});assert.equal(e.isDirty(s),false);
 s=e.reduce(s,{type:'registry',zonesBySurface:{overview:[],'ha:f1':['room_b']}});
 assert.deepEqual(e.toGeometry(s).surfaces['ha:f1'].markers,{});
 assert.deepEqual(s.retained,['ha:f1:room_a'],'orphaned zone data is reported, not silently destroyed');
 s=e.reduce(s,{type:'registry',zonesBySurface:zones});
 assert.deepEqual(e.toGeometry(s).surfaces['ha:f1'].markers.room_a,[0.2,0.2],'returns with the registry id');
});
test('guards found by mutation checks: drafts end on undo/redo/registry change, limits, retained surfaces',()=>{
 const withDraft=s=>run(s,{type:'begin_mask',surface:'ha:f1',zone:'room_b'},{type:'add_vertex',point:[0.3,0.3]});
 let s=run(fresh(),{type:'place_marker',surface:'ha:f1',zone:'room_a',point:[0.2,0.2]});
 assert.equal(e.reduce(withDraft(s),{type:'undo'}).draft,null,'undo drops an open draft');
 const u=e.reduce(s,{type:'undo'});
 assert.equal(e.reduce(withDraft(u),{type:'redo'}).draft,null,'redo drops an open draft');
 assert.equal(e.reduce(withDraft(s),{type:'registry',zonesBySurface:zones}).draft,null,'registry change drops an open draft');
 let d=run(fresh(),{type:'begin_mask',surface:'ha:f1',zone:'room_a'});
 for(let i=0;i<64;i++)d=e.reduce(d,{type:'add_vertex',point:[i/100,i%2?0.2:0.1]});
 assert.equal(d.draft.points.length,64);
 assert.equal(e.reduce(d,{type:'add_vertex',point:[0.99,0.5]}).error,'too_many_vertices');
 let m=fresh();
 for(let i=0;i<8;i++)m=draw(m,'ha:f1','room_a',sq(0.1*i,0.1,0.05));
 assert.equal(m.error,null);
 assert.equal(draw(m,'ha:f1','room_a',sq(0.9,0.5,0.05)).error,'too_many_masks');
 const kept=e.create({geometry_version:1,surfaces:{'ha:gone':{markers:{x:[0.1,0.1]}}}},zones);
 assert.deepEqual(kept.retained,['ha:gone']);
 assert.deepEqual(e.toStored(kept).surfaces['ha:gone'].markers.x,[0.1,0.1],'stored data keeps what the registry no longer knows');
 assert.equal(e.reduce(fresh(),{type:'begin_hole',surface:'ha:f1',zone:'room_a',mask:0}).error,'unknown_mask');
});

// ---- imported SVG regions (#131)
const SVG=(body,vb='0 0 200 100')=>`<svg xmlns="http://www.w3.org/2000/svg" viewBox="${vb}">${body}</svg>`;
const REGIONS=SVG('<path id="lower" d="M0 0 H100 V100 H0 Z M20 20 V40 H40 V20 Z"/><path id="annex" d="M120 10 H180 V60 H120 Z"/>');
const withImg=()=>run(fresh(),{type:'set_image',surface:'ha:f1',image:{ref:'/local/x/plan.png',width:1600,height:800}});
const storedOf=s=>e.toStored(s).surfaces['ha:f1'];

test('importing an SVG stores its numeric regions exactly, lists them unbound and is one undoable step',()=>{
 let s=run(withImg(),{type:'import_regions',surface:'ha:f1',svg:REGIONS});
 assert.equal(s.error,null);
 const r=storedOf(s).regions;
 assert.deepEqual(Object.keys(r),['lower','annex']);
 assert.equal(r.lower.rings.length,2,'hole ring kept');assert.deepEqual(r.lower.rings[1],[[0.1,0.2],[0.1,0.4],[0.2,0.4],[0.2,0.2]]);
 assert.equal(r.lower.fill_rule,'evenodd');
 assert.deepEqual(e.listRegions(s,'ha:f1'),[{id:'lower',rings:2,vertices:8,target:null},{id:'annex',rings:1,vertices:4,target:null}]);
 assert.equal(e.isDirty(s),true);
 s=e.reduce(s,{type:'undo'});assert.equal(storedOf(s).regions,undefined);
});
test('a rejected import keeps the existing configuration and reports the parser code',()=>{
 const base=run(withImg(),{type:'import_regions',surface:'ha:f1',svg:REGIONS});
 for(const [svg,code] of [[SVG('<script>x</script>'),'import_unsupported_element'],[SVG('<path id="p" d="M0 0 C1 1 2 2 3 3 Z"/>'),'import_unsupported_command'],['not svg','import_not_svg'],[SVG('<path id="p" d="M0 0 H1 V1 Z" transform="x"/>'),'import_unsupported_transform']]){
  const r=e.reduce(base,{type:'import_regions',surface:'ha:f1',svg});
  assert.equal(r.error,code);assert.deepEqual(e.toStored(r),e.toStored(base));assert.equal(r.past.length,base.past.length);
 }
 assert.equal(e.reduce(base,{type:'import_regions',surface:'nope',svg:REGIONS}).error,'unknown_surface');
 assert.equal(e.reduce(base,{type:'import_regions',surface:'ha:f1',svg:42}).error,'import_not_svg');
});
test('regions bind to a registry target; several regions may share one; unbind keeps the region',()=>{
 let s=run(withImg(),{type:'import_regions',surface:'ha:f1',svg:REGIONS},{type:'bind_region',surface:'ha:f1',region:'lower',target:'room_a'},{type:'bind_region',surface:'ha:f1',region:'annex',target:'room_a'});
 assert.deepEqual(storedOf(s).bindings,{lower:'room_a',annex:'room_a'});
 assert.deepEqual(e.listRegions(s,'ha:f1').map(r=>r.target),['room_a','room_a']);
 assert.equal(e.reduce(s,{type:'bind_region',surface:'ha:f1',region:'ghost',target:'room_a'}).error,'unknown_region');
 assert.equal(e.reduce(s,{type:'bind_region',surface:'ha:f1',region:'lower',target:'room_zzz'}).error,'unknown_zone');
 s=e.reduce(s,{type:'bind_region',surface:'ha:f1',region:'lower',target:'room_b'});assert.equal(storedOf(s).bindings.lower,'room_b','rebind');
 s=e.reduce(s,{type:'unbind_region',surface:'ha:f1',region:'lower'});
 assert.deepEqual(storedOf(s).bindings,{annex:'room_a'});assert.ok(storedOf(s).regions.lower);
 assert.equal(e.reduce(s,{type:'unbind_region',surface:'ha:f1',region:'lower'}).error,'not_bound');
 const o=run(fresh(),{type:'set_image',surface:'overview',image:{ref:'/local/x/o.png',width:1600,height:800}},{type:'import_regions',surface:'overview',svg:SVG('<path id="floor1" d="M0 0 H10 V10 Z"/>')},{type:'bind_region',surface:'overview',region:'floor1',target:'ha:f1'});
 assert.equal(o.error,null,'the overview can bind a floor key');
});
test('removing a region removes its binding; re-importing keeps bindings of regions that return',()=>{
 let s=run(withImg(),{type:'import_regions',surface:'ha:f1',svg:REGIONS},{type:'bind_region',surface:'ha:f1',region:'lower',target:'room_a'},{type:'remove_region',surface:'ha:f1',region:'lower'});
 assert.deepEqual(Object.keys(storedOf(s).regions),['annex']);assert.equal(storedOf(s).bindings.lower,undefined);
 assert.equal(e.reduce(s,{type:'remove_region',surface:'ha:f1',region:'lower'}).error,'unknown_region');
 let t=run(withImg(),{type:'import_regions',surface:'ha:f1',svg:REGIONS},{type:'bind_region',surface:'ha:f1',region:'lower',target:'room_a'},
  {type:'import_regions',surface:'ha:f1',svg:SVG('<path id="other" d="M0 0 H10 V10 Z"/>')});
 assert.deepEqual(Object.keys(storedOf(t).regions),['other'],'replace semantics');
 assert.equal(storedOf(t).bindings.lower,'room_a','orphaned binding is retained');
 assert.deepEqual(e.listRegions(t,'ha:f1').map(r=>r.id),['other']);
 t=e.reduce(t,{type:'import_regions',surface:'ha:f1',svg:REGIONS});
 assert.equal(e.listRegions(t,'ha:f1').find(r=>r.id==='lower').target,'room_a','binding returns with the region');
});
test('save and reload round trip: stored geometry survives create() unchanged and renders through the runtime normalizer',()=>{

 let s=run(withImg(),{type:'import_regions',surface:'ha:f1',svg:REGIONS},{type:'bind_region',surface:'ha:f1',region:'lower',target:'room_a'},{type:'place_marker',surface:'ha:f1',zone:'room_b',point:[0.5,0.5]},
  {type:'saved'});
 const again=e.create(JSON.parse(JSON.stringify(e.toStored(s))),zones);
 assert.deepEqual(e.toStored(again),e.toStored(s));assert.equal(e.isDirty(again),false);
 const view=g.normalizeLayout(e.toStored(s),zones);
 assert.deepEqual(view.errors,[]);assert.equal(view.layout.surfaces['ha:f1'].bindings.lower,'room_a');
 assert.deepEqual(view.layout.surfaces['ha:f1'].regions.lower.rings,storedOf(s).regions.lower.rings,'identical numbers');
});
test('legacy configuration without regions is unaffected and polygon masks coexist with imports',()=>{
 let s=draw(withImg(),'ha:f1','room_a',sq(0.1,0.1,0.3));
 s=run(s,{type:'import_regions',surface:'ha:f1',svg:REGIONS});
 assert.equal(storedOf(s).masks.room_a.length,1);assert.ok(storedOf(s).regions.lower);
 assert.deepEqual(e.listRegions(fresh(),'ha:f1'),[]);assert.deepEqual(e.listRegions(fresh(),'nope'),[]);
});
const SQ=SVG('<path id="p" d="M0 0 H10 V10 Z"/>','0 0 100 100');
const align=(s,over)=>e.reduce(s,{type:'set_alignment',surface:'ha:f1',zoom:1,pan_x:0.5,pan_y:0.5,...over});
const IMG=(w,h,ref)=>({type:'set_image',surface:'ha:f1',image:{ref:ref||'/local/x/i.png',width:w,height:h}});
test('importing regions fixes the reference canvas from the viewBox, whichever of image and SVG comes first',()=>{
 // SVG first, no image at all
 const a=run(fresh(),{type:'import_regions',surface:'ha:f1',svg:SQ});
 assert.deepEqual(storedOf(a).alignment,{aspect_ratio:1,zoom:1,pan_x:0.5,pan_y:0.5});
 assert.equal(storedOf(a).image,undefined);
 // then an 800x600 image of another ratio: accepted, cropped to cover, regions untouched
 const b=run(a,IMG(800,600));
 assert.equal(storedOf(b).image.width,800);assert.deepEqual(storedOf(b).alignment,storedOf(a).alignment);
 assert.deepEqual(storedOf(b).regions,storedOf(a).regions);
 // image first, other ratio, no markers/masks: same result
 const c=run(withImg(),{type:'import_regions',surface:'ha:f1',svg:SQ});
 assert.equal(storedOf(c).alignment.aspect_ratio,1);assert.equal(storedOf(c).image.width,1600);
 // the runtime accepts the stored result
 for(const s of [b,c]){const v=g.normalizeLayout(e.toStored(s),zones);assert.deepEqual(v.errors,[]);assert.ok(v.layout.surfaces['ha:f1'].alignment);}
 // one undo step each
 assert.equal(storedOf(e.reduce(a,{type:'undo'})),undefined);
});
test('a fixed reference canvas: re-importing needs the same ratio; legacy markers/masks must still fit the image',()=>{
 const a=run(fresh(),{type:'import_regions',surface:'ha:f1',svg:SQ});
 const wide=e.reduce(a,{type:'import_regions',surface:'ha:f1',svg:REGIONS});
 assert.equal(wide.error,'aspect_mismatch');assert.deepEqual(e.toStored(wide),e.toStored(a),'unchanged');
 assert.equal(e.reduce(a,{type:'import_regions',surface:'ha:f1',svg:SVG('<path id="q" d="M0 0 H5 V5 Z"/>','0 0 100 101')}).error,null,'within 1%');
 // a marker was placed against the image ratio (no alignment yet): a square SVG does not fit a 2:1 image
 const marked=run(withImg(),{type:'place_marker',surface:'ha:f1',zone:'room_a',point:[0.5,0.5]});
 assert.equal(e.reduce(marked,{type:'import_regions',surface:'ha:f1',svg:SQ}).error,'aspect_mismatch');
 assert.equal(e.reduce(marked,{type:'import_regions',surface:'ha:f1',svg:REGIONS}).error,null,'same ratio as the image');
});
test('set_alignment changes zoom and pan only; the reference ratio is fixed and the edit is one undoable step',()=>{
 const a=run(withImg(),{type:'import_regions',surface:'ha:f1',svg:SQ});
 const z=align(a,{zoom:2,pan_x:0.25,pan_y:1});
 assert.equal(z.error,null);assert.deepEqual(storedOf(z).alignment,{aspect_ratio:1,zoom:2,pan_x:0.25,pan_y:1});
 assert.deepEqual(storedOf(e.reduce(z,{type:'undo'})).alignment,storedOf(a).alignment);
 for(const bad of [{zoom:0.5},{zoom:9},{pan_x:-0.1},{pan_y:1.1},{zoom:'2'},{zoom:NaN},{pan_x:undefined}]){
  const r=align(a,bad);assert.equal(r.error,'invalid_alignment',JSON.stringify(bad));assert.deepEqual(e.toStored(r),e.toStored(a));
 }
 assert.equal(e.reduce(a,{type:'set_alignment',surface:'nope',zoom:1,pan_x:0,pan_y:0}).error,'unknown_surface');
 assert.equal(align(withImg(),{}).error,'no_reference','no reference canvas until a mask file is imported');
 // a request cannot smuggle a new ratio in
 const sneaky=e.reduce(a,{type:'set_alignment',surface:'ha:f1',zoom:1,pan_x:0.5,pan_y:0.5,aspect_ratio:3});
 assert.equal(storedOf(sneaky).alignment.aspect_ratio,1);
});
test('with an alignment the image may be replaced or cleared; without one the legacy rules still protect regions',()=>{
 const a=run(withImg(),{type:'import_regions',surface:'ha:f1',svg:SQ});
 const cleared=e.reduce(a,{type:'clear_image',surface:'ha:f1'});
 assert.equal(cleared.error,null);assert.equal(storedOf(cleared).image,undefined);
 assert.deepEqual(storedOf(cleared).alignment,storedOf(a).alignment,'the reference canvas is retained');
 const again=run(cleared,IMG(800,600));assert.equal(storedOf(again).image.height,600);
 assert.equal(align(again,{zoom:3,pan_x:0,pan_y:0}).error,null);
 // legacy: regions stored by the previous editor (no alignment, image-ratio coordinates)
 const legacy=e.create({geometry_version:1,surfaces:{'ha:f1':{image:{ref:'/local/x/plan.png',width:1600,height:800},regions:{t:{fill_rule:'evenodd',rings:[[[0,0],[0.5,0],[0.5,0.5]]]}}}}},zones);
 const clr=e.reduce(legacy,{type:'clear_image',surface:'ha:f1'});
 assert.equal(clr.error,'image_in_use');assert.deepEqual(e.toStored(clr),e.toStored(legacy));
 assert.equal(e.reduce(legacy,IMG(500,500)).error,'aspect_mismatch');
 assert.equal(e.reduce(legacy,IMG(3200,1600)).error,null);
 // image-less legacy regions: clearing is a no-op, the first image is accepted
 const bare=e.create({geometry_version:1,surfaces:{'ha:f1':{regions:{t:{fill_rule:'evenodd',rings:[[[0,0],[0.5,0],[0.5,0.5]]]}}}}},zones);
 assert.equal(e.reduce(bare,{type:'clear_image',surface:'ha:f1'}).error,null);
 const attach=e.reduce(bare,IMG(800,600));
 assert.equal(attach.error,'reference_required','an image cannot invent the reference of legacy regions');assert.deepEqual(e.toStored(attach),e.toStored(bare));
 const reimported=run(bare,{type:'import_regions',surface:'ha:f1',svg:SQ},IMG(800,600));
 assert.equal(storedOf(reimported).image.width,800,'re-importing establishes the reference, then any image is cropped to it');
 assert.equal(e.reduce(fresh(),{type:'clear_image',surface:'ha:f1'}).error,null);
 assert.equal(e.reduce(withImg(),{type:'clear_image',surface:'ha:f1'}).error,null,'no regions: clearing is fine');
 assert.equal(e.reduce(withImg(),IMG(500,500)).error,null,'no regions: any image is fine');
});
