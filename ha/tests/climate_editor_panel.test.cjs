// Climate Lab editor panel model (#32, #33): selection, messages, preview paths and the view model over the editor
// reducer. No DOM, no Home Assistant, no network: the DOM layer renders exactly what these functions return.
const {test}=require('node:test');
const assert=require('node:assert/strict');
const panel=require('../src/climate-editor-panel.js');
const editor=require('../src/climate-editor.js');

const zones={overview:['ha:f1'],'ha:f1':['room_a','room_b']};
const img={ref:'/local/x/plan.png',width:800,height:600};
const SVG=(body,vb='0 0 800 600')=>`<svg xmlns="http://www.w3.org/2000/svg" viewBox="${vb}">${body}</svg>`;
// "lower" is a compound path: an outer ring with a hole and a disconnected island; "annex" is a triangle.
const REGIONS=SVG('<path id="lower" d="M80 60 H720 V540 H80 Z M240 180 V420 H480 V180 Z M600 100 H700 V200 H600 Z"/><path id="annex" d="M0 0 H80 V60 Z"/>');
const fresh=()=>panel.create(undefined,zones);
const go=(m,...intents)=>intents.reduce((x,i)=>panel.dispatch(x,i),m);
const onFloor=()=>go(fresh(),{type:'select_surface',surface:'ha:f1'});
const imported=()=>go(onFloor(),{type:'set_image',image:img},{type:'import_svg',svg:REGIONS});
const rows=m=>panel.view(m).rows;

test('a new panel is empty, clean and has nothing selected',()=>{
 const v=panel.view(fresh());
 assert.equal(v.surface,null);assert.deepEqual(v.rows,[]);assert.deepEqual(v.targets,[]);assert.deepEqual(v.orphans,[]);
 assert.deepEqual(v.surfaces.map(s=>[s.id,s.regions,s.selected]),[['overview',0,false],['ha:f1',0,false]]);
 assert.equal(v.dirty,false);assert.equal(v.status.ok,true);
 assert.deepEqual(v.can,{import:false,align:false,assign:false,unassign:false,remove:false,undo:false,redo:false,save:false});
});

test('choosing a surface lists its zones as bind targets; an unknown surface is refused and changes nothing',()=>{
 const m=onFloor(),v=panel.view(m);
 assert.equal(v.surface,'ha:f1');assert.equal(v.can.import,true);
 assert.deepEqual(v.targets,[{id:'room_a',uses:0,current:false},{id:'room_b',uses:0,current:false}]);
 assert.deepEqual(v.surfaces.map(s=>s.selected),[false,true]);
 const bad=panel.dispatch(m,{type:'select_surface',surface:'nope'});
 assert.equal(bad.status.ok,false);assert.equal(bad.status.code,'unknown_surface');
 assert.equal(bad.ui.surface,'ha:f1');assert.match(bad.status.text,/unknown floor or overview/i);
});

test('importing regions lists them with ring and vertex counts and reports the count',()=>{
 const m=imported();
 assert.equal(m.status.ok,true);assert.equal(m.status.text,'Imported 2 regions.');
 assert.deepEqual(rows(m).map(r=>[r.id,r.rings,r.vertices,r.bound,r.target]),[['lower',3,12,false,null],['annex',1,3,false,null]]);
 assert.match(rows(m)[0].label,/lower.*3 rings.*not bound/i);
 assert.equal(panel.view(m).dirty,true);assert.equal(panel.view(m).can.undo,true);
 assert.equal(go(onFloor(),{type:'set_image',image:img},{type:'import_svg',svg:SVG('<path id="solo" d="M0 0 H80 V60 Z"/>')}).status.text,'Imported 1 region.');
 assert.deepEqual(panel.view(m).surfaces.map(s=>s.regions),[0,2]);
});

test('an import needs a chosen surface and a valid file; a rejected import leaves everything unchanged',()=>{
 assert.equal(panel.dispatch(fresh(),{type:'import_svg',svg:REGIONS}).status.code,'no_surface');
 assert.match(panel.dispatch(fresh(),{type:'import_svg',svg:REGIONS}).status.text,/choose a floor or overview first/i);
 const base=imported();
 const unsafe=[
  ['<script>alert(1)</script><path id="a" d="M0 0 H80 V60 Z"/>','import_'],
  ['<path id="a" d="M0 0 C1 1 2 2 3 3 Z"/>','unsupported path command'],
  ['<path id="a" d="M0 0 H80 V60 Z" transform="scale(2)"/>','import_'],
 ];
 for(const [body,expect] of unsafe){
  const r=panel.dispatch(base,{type:'import_svg',svg:SVG(body)});
  assert.equal(r.status.ok,false,body);assert.deepEqual(r.state,base.state,'configuration intact: '+body);
  assert.ok(String(r.status.code).startsWith('import_'),r.status.code);
  assert.ok(r.status.text.length>10&&!r.status.text.includes('<'),'message is plain text: '+r.status.text);
  if(!expect.startsWith('import_'))assert.match(r.status.text,new RegExp(expect,'i'));
 }
 assert.equal(panel.dispatch(base,{type:'import_svg',svg:42}).status.ok,false);
 // every problem is listed (bounded), with the offending command named and nothing but sanitized text
 const two=panel.dispatch(base,{type:'import_svg',svg:SVG('<path id="a" d="M0 0 l5 5 Z"/><path id="b" d="M0 0 Q1 1 2 2 Z"/><path id="c" d="M0 0 H10 V10 Z" transform="x"/>')});
 assert.equal(two.status.details.length,3);
 assert.match(two.status.details[0].text,/path command "l"/);assert.match(two.status.details[1].text,/path command "Q"/);
 assert.equal(two.status.details[2].code,'unsupported_transform');
 assert.match(two.status.text,/3 problems/);assert.deepEqual(two.state,base.state);
 assert.deepEqual(panel.dispatch(base,{type:'select_region',region:'ghost'}).status.details,[]);
 // no image needed: the SVG viewBox is the reference canvas
 const bare=panel.dispatch(onFloor(),{type:'import_svg',svg:SVG('<path id="a" d="M0 0 H80 V60 Z"/>','0 0 100 100')});
 assert.equal(bare.status.ok,true);assert.equal(panel.view(bare).alignment.aspect_ratio,1);
});

test('alignment: the viewBox fixes the reference canvas; any image ratio is cropped to cover it, with zoom and pan',()=>{
 const sq=SVG('<path id="a" d="M0 0 H80 V60 Z"/>','0 0 100 100');
 const m=go(onFloor(),{type:'import_svg',svg:sq});
 assert.equal(panel.view(m).can.align,true);assert.deepEqual(panel.view(m).alignment,{aspect_ratio:1,zoom:1,pan_x:0.5,pan_y:0.5});
 assert.equal(panel.view(m).background,null,'no image yet');
 const withImage=go(m,{type:'set_image',image:img});
 const bg=panel.view(withImage).background;
 assert.equal(bg.ref,img.ref);
 // 800x600 over a 1:1 canvas: the width exceeds the canvas by 1/3, centred
 assert.ok(Math.abs(bg.height-1)<1e-12&&Math.abs(bg.width-800/600)<1e-12&&Math.abs(bg.left+(800/600-1)/2)<1e-12&&bg.top===0);
 const zoomed=go(withImage,{type:'set_alignment',zoom:2,pan_x:0,pan_y:1});
 assert.equal(zoomed.status.text,'Alignment set.');
 const z=panel.view(zoomed);assert.deepEqual([z.alignment.zoom,z.alignment.pan_x,z.alignment.pan_y],[2,0,1]);
 assert.equal(z.background.left,0);assert.ok(Math.abs(z.background.top+(z.background.height-1))<1e-12);
 assert.equal(z.dirty,true);assert.equal(go(zoomed,{type:'undo'}).status.text,'Undone.');
 // rejected: state unchanged, plain text
 const bad=panel.dispatch(withImage,{type:'set_alignment',zoom:99,pan_x:0.5,pan_y:0.5});
 assert.equal(bad.status.code,'invalid_alignment');assert.match(bad.status.text,/zoom is 1 to 8/);assert.deepEqual(bad.state,withImage.state);
 const noRef=panel.dispatch(go(onFloor(),{type:'set_image',image:img}),{type:'set_alignment',zoom:1,pan_x:0.5,pan_y:0.5});
 assert.equal(noRef.status.code,'no_reference');assert.equal(panel.view(go(onFloor(),{type:'set_image',image:img})).can.align,false);
 assert.equal(panel.dispatch(fresh(),{type:'set_alignment',zoom:1,pan_x:0,pan_y:0}).status.code,'no_surface');
 // a second file must keep the reference ratio; the image can be replaced by any ratio and cleared
 const other=panel.dispatch(withImage,{type:'import_svg',svg:REGIONS});
 assert.equal(other.status.code,'aspect_mismatch');assert.deepEqual(other.state,withImage.state);
 const swapped=panel.dispatch(withImage,{type:'set_image',image:{ref:'/local/x/sq.png',width:500,height:500}});
 assert.equal(swapped.status.ok,true);assert.equal(panel.view(swapped).background.width,1);
 const bad2=panel.dispatch(withImage,{type:'set_image',image:{ref:'data:image/png;base64,AA',width:1,height:1}});
 assert.equal(bad2.status.code,'invalid_image');
 assert.equal(panel.dispatch(withImage,{type:'set_image',image:{ref:'/local/x/p.png',width:800,height:600}}).state.raw.surfaces['ha:f1'].alignment.zoom,1);
});

test('selecting, highlighting and clearing a region; unknown regions are refused',()=>{
 let m=imported();
 m=panel.dispatch(m,{type:'select_region',region:'annex'});
 assert.deepEqual(rows(m).map(r=>[r.id,r.selected]),[['lower',false],['annex',true]]);
 assert.equal(panel.view(m).can.assign,true);assert.equal(panel.view(m).can.remove,true);assert.equal(panel.view(m).can.unassign,false);
 m=panel.dispatch(m,{type:'hover_region',region:'lower'});
 assert.deepEqual(rows(m).map(r=>r.highlighted),[true,false]);
 m=panel.dispatch(m,{type:'hover_region',region:null});assert.deepEqual(rows(m).map(r=>r.highlighted),[false,false]);
 m=panel.dispatch(m,{type:'hover_region',region:'ghost'});assert.equal(m.ui.hover,null,'hovering a missing region just highlights nothing');
 assert.equal(panel.dispatch(m,{type:'select_region',region:'ghost'}).status.code,'unknown_region');
 assert.equal(panel.dispatch(fresh(),{type:'select_region',region:'lower'}).status.code,'no_surface');
 m=panel.dispatch(m,{type:'clear_selection'});assert.equal(m.ui.selected,null);assert.equal(panel.view(m).can.assign,false);
 assert.equal(panel.dispatch(m,{type:'hover_region',region:'lower'}).ui.hover,'lower');
});

test('assign and unassign bind the selected region; several regions can share one target',()=>{
 let m=go(imported(),{type:'select_region',region:'lower'},{type:'assign',target:'room_a'});
 assert.equal(m.status.ok,true);assert.match(m.status.text,/lower.*room_a/);
 assert.deepEqual(rows(m).map(r=>[r.id,r.bound,r.target]),[['lower',true,'room_a'],['annex',false,null]]);
 assert.match(rows(m)[0].label,/bound to room_a/i);
 m=go(m,{type:'select_region',region:'annex'},{type:'assign',target:'room_a'});
 assert.deepEqual(panel.view(m).targets,[{id:'room_a',uses:2,current:true},{id:'room_b',uses:0,current:false}]);
 m=go(m,{type:'assign',target:'room_b'});
 assert.deepEqual(panel.view(m).targets.map(t=>[t.id,t.uses,t.current]),[['room_a',1,false],['room_b',1,true]],'rebinding moves it');
 assert.equal(panel.view(m).can.unassign,true);
 m=panel.dispatch(m,{type:'unassign'});
 assert.deepEqual(rows(m).map(r=>r.bound),[true,false]);assert.equal(rows(m)[1].id,'annex');
 assert.equal(panel.dispatch(m,{type:'unassign'}).status.code,'not_bound');
 assert.equal(panel.dispatch(m,{type:'assign',target:'room_zzz'}).status.code,'unknown_zone');
 assert.equal(panel.dispatch(go(imported()),{type:'assign',target:'room_a'}).status.code,'no_region_selected');
 assert.equal(panel.dispatch(imported(),{type:'unassign'}).status.code,'no_region_selected');
 assert.equal(panel.dispatch(imported(),{type:'remove_region'}).status.code,'no_region_selected');
});

test('removing a region drops it and its selection; undo and redo walk the edits and clear stale selection',()=>{
 let m=go(imported(),{type:'select_region',region:'lower'},{type:'assign',target:'room_a'},{type:'remove_region'});
 assert.deepEqual(rows(m).map(r=>r.id),['annex']);assert.equal(m.ui.selected,null);assert.match(m.status.text,/removed/i);
 m=panel.dispatch(m,{type:'undo'});assert.deepEqual(rows(m).map(r=>r.id),['lower','annex']);assert.equal(rows(m)[0].target,'room_a');
 assert.equal(panel.view(m).can.redo,true);
 m=go(m,{type:'select_region',region:'lower'},{type:'redo'});
 assert.deepEqual(rows(m).map(r=>r.id),['annex']);assert.equal(m.ui.selected,null,'the selected region no longer exists');
 assert.equal(panel.dispatch(fresh(),{type:'undo'}).status.code,'nothing_to_undo');
 assert.equal(panel.dispatch(fresh(),{type:'redo'}).status.code,'nothing_to_redo');
});

test('orphaned bindings are retained and come back when the region is imported again',()=>{
 let m=go(imported(),{type:'select_region',region:'lower'},{type:'assign',target:'room_a'},
  {type:'import_svg',svg:SVG('<path id="other" d="M0 0 H80 V60 Z"/>')});
 assert.deepEqual(rows(m).map(r=>r.id),['other']);
 assert.deepEqual(panel.view(m).orphans,[{region:'lower',target:'room_a'}]);
 assert.equal(m.ui.selected,null);
 m=panel.dispatch(m,{type:'import_svg',svg:REGIONS});
 assert.deepEqual(panel.view(m).orphans,[]);
 assert.equal(rows(m).find(r=>r.id==='lower').target,'room_a');
});

test('the registry can change under the editor: stale selections are dropped and unknown data is retained and listed',()=>{
 let m=go(imported(),{type:'select_region',region:'lower'},{type:'assign',target:'room_b'});
 m=panel.dispatch(m,{type:'registry',zonesBySurface:{overview:['ha:f1'],'ha:f1':['room_a']}});
 assert.deepEqual(panel.view(m).targets.map(t=>t.id),['room_a']);
 assert.deepEqual(panel.view(m).retained,[],'bindings are not zone data');
 assert.equal(rows(m)[0].bound,false,'a binding to a vanished zone is not shown as bound');
 m=panel.dispatch(m,{type:'registry',zonesBySurface:{overview:['ha:f1']}});
 assert.equal(m.ui.surface,null);assert.equal(m.ui.selected,null);assert.deepEqual(panel.view(m).rows,[]);
 assert.ok(panel.view(m).retained.includes('ha:f1'),'the stored surface is kept for when it returns');
});

test('save state: marking saved clears the dirty flag and edits set it again',()=>{
 let m=imported();assert.equal(panel.view(m).dirty,true);assert.equal(panel.view(m).can.save,true);
 m=panel.dispatch(m,{type:'mark_saved'});assert.equal(panel.view(m).dirty,false);assert.equal(panel.view(m).can.save,false);
 m=go(m,{type:'select_region',region:'lower'},{type:'assign',target:'room_a'});assert.equal(panel.view(m).dirty,true);
 assert.deepEqual(panel.toStored(m),editor.toStored(m.state));
});

test('preview paths: exact even-odd path data built from validated numbers, with selection and binding state',()=>{
 let m=go(imported(),{type:'select_region',region:'lower'},{type:'assign',target:'room_a'},{type:'hover_region',region:'annex'});
 const p=panel.previewPaths(m);
 assert.equal(panel.VIEWBOX,'0 0 1 1');
 assert.deepEqual(p.map(x=>x.id),['lower','annex']);
 assert.equal(p[0].d,'M0.1 0.1 L0.9 0.1 L0.9 0.9 L0.1 0.9 Z M0.3 0.3 L0.3 0.7 L0.6 0.7 L0.6 0.3 Z M0.75 '+String(100/600)+' L0.875 '+String(100/600)+' L0.875 '+String(200/600)+' L0.75 '+String(200/600)+' Z');
 assert.equal(p[1].d,'M0 0 L0.1 0 L0.1 0.1 Z');
 assert.ok(p.every(x=>x.fillRule==='evenodd'&&x.opacity===0.34));
 assert.deepEqual(p.map(x=>[x.state,x.selected,x.highlighted,x.bound,x.target]),[['selected',true,false,true,'room_a'],['highlighted',false,true,false,null]]);
 m=go(m,{type:'clear_selection'},{type:'hover_region',region:null});
 assert.deepEqual(panel.previewPaths(m).map(x=>x.state),['bound','unbound']);
 for(const x of panel.previewPaths(m))assert.match(x.d,/^[MLZ0-9. e-]+$/,'only generated path characters');
 assert.deepEqual(panel.previewPaths(fresh()),[]);
});

test('preview numbers are lossless: no rounding, only digits, dots, exponents and the letters M L Z',()=>{
 const stored={geometry_version:1,surfaces:{'ha:f1':{regions:{t:{fill_rule:'evenodd',rings:[[[1e-7,0],[0.5,0],[0.5,1/3]]]}}}}};
 const m=panel.dispatch(panel.create(stored,zones),{type:'select_surface',surface:'ha:f1'});
 const d=panel.previewPaths(m)[0].d;
 assert.equal(d,'M1e-7 0 L0.5 0 L0.5 '+String(1/3)+' Z');
 assert.match(d,/^[MLZ0-9. e-]+$/);
 // reviewer fixture: a 0.00004-wide sliver in a 100x100 viewBox must not collapse to a zero-width path
 const svg=SVG('<path id="sliver" d="M0 0 H0.00004 V100 H0 Z"/>','0 0 100 100');
 const sq=go(onFloor(),{type:'set_image',image:{ref:'/local/x/sq.png',width:500,height:500}},{type:'import_svg',svg});
 assert.equal(sq.status.ok,true);
 const w=String(0.00004/100);
 assert.equal(panel.previewPaths(sq)[0].d,'M0 0 L'+w+' 0 L'+w+' 1 L0 1 Z');
 assert.ok(Number(w)>0&&Number(w)<1e-6,'the sliver keeps its width');
});

test('every reducer and import error has a specific plain-text message; unknown codes are neutral and sanitized',()=>{
 const codes=['unknown_surface','unknown_zone','unknown_region','unknown_mask','invalid_image','invalid_point','invalid_polygon','invalid_mask','invalid_vertex',
  'invalid_import','aspect_mismatch','image_in_use','no_reference','reference_required','invalid_alignment','not_bound','no_draft','duplicate_vertex','too_many_vertices','too_many_masks','nothing_to_undo','nothing_to_redo','unknown_action',
  'no_surface','no_region_selected',
  'duplicate_id','invalid_id','invalid_viewbox','malformed_markup','missing_id','no_regions','not_svg','too_large','too_many_regions','unsupported_attribute',
  'unsupported_doctype','unsupported_element','unsupported_fill_rule','unsupported_markup','unsupported_transform','degenerate_ring','malformed_path','out_of_view',
  'too_many_rings','unsupported_command'];
 const seen=new Set();
 for(const c of codes){
  for(const code of [c,'import_'+c]){
   const t=panel.describeError(code);
   assert.ok(typeof t==='string'&&t.length>8,code);assert.doesNotMatch(t,/^Something went wrong/,code);
  }
  const t=panel.describeError(c);assert.ok(!seen.has(t),'distinct message: '+c);seen.add(t);
 }
 assert.match(panel.describeError('zzz_new_code'),/^Something went wrong \(zzz_new_code\)\.$/);
 assert.match(panel.describeError('<img onerror=1>'),/^Something went wrong \(unexpected error\)\.$/);
 assert.match(panel.describeError(undefined),/unexpected error/);
 assert.match(panel.describeError('unsupported_command','l'),/path command "l"/);
 assert.doesNotMatch(panel.describeError('unsupported_command','<b>'),/[<>]/);
 assert.equal(panel.dispatch(fresh(),{type:'bogus'}).status.code,'unknown_action');
 assert.equal(panel.dispatch(fresh(),null).status.code,'unknown_action');
});

test('the model is immutable: dispatch never edits its input',()=>{
 const m=imported(),snap=JSON.stringify(m);
 panel.dispatch(m,{type:'select_region',region:'lower'});panel.dispatch(m,{type:'import_svg',svg:'x'});panel.view(m);panel.previewPaths(m);
 assert.equal(JSON.stringify(m),snap);
});
