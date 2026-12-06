const {test}=require('node:test');
const assert=require('node:assert/strict');
const e=require('../src/climate-editor.js');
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
test('the SVG must match the aspect ratio of the surface image when one is set',()=>{
 assert.equal(e.reduce(withImg(),{type:'import_regions',surface:'ha:f1',svg:SVG('<path id="p" d="M0 0 H10 V10 Z"/>','0 0 100 100')}).error,'aspect_mismatch');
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
 const g=require('../src/climate-geometry.js');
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
test('replacing the image keeps the aspect ratio the imported regions were validated against',()=>{
 const base=run(withImg(),{type:'import_regions',surface:'ha:f1',svg:REGIONS});
 const square=e.reduce(base,{type:'set_image',surface:'ha:f1',image:{ref:'/local/x/sq.png',width:500,height:500}});
 assert.equal(square.error,'aspect_mismatch');assert.deepEqual(e.toStored(square),e.toStored(base),'image and regions unchanged');
 const sameRatio=e.reduce(base,{type:'set_image',surface:'ha:f1',image:{ref:'/local/x/big.png',width:3200,height:1600}});
 assert.equal(sameRatio.error,null);assert.equal(storedOf(sameRatio).image.ref,'/local/x/big.png');
 const near=e.reduce(base,{type:'set_image',surface:'ha:f1',image:{ref:'/local/x/near.png',width:1610,height:800}});
 assert.equal(near.error,null,'within the 1% tolerance of the import check');
 const noRegions=e.reduce(withImg(),{type:'set_image',surface:'ha:f1',image:{ref:'/local/x/sq.png',width:500,height:500}});
 assert.equal(noRegions.error,null,'without regions any image is fine');
 const firstImage=e.reduce(fresh(),{type:'set_image',surface:'ha:f1',image:{ref:'/local/x/sq.png',width:500,height:500}});
 assert.equal(firstImage.error,null);
 const imageFirst=e.reduce(fresh(),{type:'import_regions',surface:'ha:f1',svg:SVG('<path id="p" d="M0 0 H10 V10 Z"/>','0 0 100 100')});
 assert.equal(imageFirst.error,'image_required','regions need an image to be validated against');
 assert.deepEqual(e.toStored(imageFirst),e.toStored(fresh()),'nothing changed');
 // square SVG, then an 800x600 image: the old order that used to bypass the check
 assert.equal(e.reduce(withImg(),{type:'import_regions',surface:'ha:f1',svg:SVG('<path id="p" d="M0 0 H10 V10 Z"/>','0 0 100 100')}).error,'aspect_mismatch');
 const sq=run(fresh(),{type:'set_image',surface:'ha:f1',image:{ref:'/local/x/sq.png',width:500,height:500}});
 const sqRegions=run(sq,{type:'import_regions',surface:'ha:f1',svg:SVG('<path id="p" d="M0 0 H10 V10 Z"/>','0 0 100 100')});
 const wide={type:'set_image',surface:'ha:f1',image:{ref:'/local/x/p.png',width:800,height:600}};
 assert.equal(e.reduce(sqRegions,wide).error,'aspect_mismatch');
 assert.equal(e.reduce(e.reduce(sqRegions,{type:'undo'}),wide).error,null,'after undoing the import there are no regions to protect');
});
test('the image cannot be cleared while regions exist, so clear and re-add cannot stretch them',()=>{
 const sqSvg=SVG('<path id="p" d="M0 0 H10 V10 Z"/>','0 0 100 100');
 const sq=run(fresh(),{type:'set_image',surface:'ha:f1',image:{ref:'/local/x/sq.png',width:500,height:500}},{type:'import_regions',surface:'ha:f1',svg:sqSvg});
 const cleared=e.reduce(sq,{type:'clear_image',surface:'ha:f1'});
 assert.equal(cleared.error,'image_in_use');assert.deepEqual(e.toStored(cleared),e.toStored(sq),'image and regions unchanged');
 assert.equal(e.reduce(sq,{type:'clear_image',surface:'nope'}).error,'unknown_surface');
 // after the regions are gone (removed or the import undone) the image can be cleared and replaced freely
 const removed=run(sq,{type:'remove_region',surface:'ha:f1',region:'p'});
 const free=run(removed,{type:'clear_image',surface:'ha:f1'},{type:'set_image',surface:'ha:f1',image:{ref:'/local/x/w.png',width:800,height:600}});
 assert.equal(storedOf(free).image.width,800);
 assert.equal(e.reduce(withImg(),{type:'clear_image',surface:'ha:f1'}).error,null,'no regions: clearing is fine');
 assert.equal(e.reduce(fresh(),{type:'clear_image',surface:'ha:f1'}).error,null,'nothing to clear');
 // legacy: regions stored without an image stay editable; clearing a missing image changes nothing
 const legacy=e.create({geometry_version:1,surfaces:{'ha:f1':{regions:{t:{fill_rule:'evenodd',rings:[[[0,0],[0.5,0],[0.5,0.5]]]}}}}},zones);
 assert.equal(e.reduce(legacy,{type:'clear_image',surface:'ha:f1'}).error,null);
});
