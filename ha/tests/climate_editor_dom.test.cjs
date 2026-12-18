const {test}=require('node:test');
const assert=require('node:assert/strict');
const dom=require('../src/climate-editor-dom.js');

// A minimal DOM: just what the editor uses. No innerHTML anywhere, so any use of it would be a test failure.
class Node{
 constructor(tag){this.tag=tag;this.attrs={};this.children=[];this.listeners={};this.style={};this._text='';this.value='';this.disabled=false;this.files=null;}
 setAttribute(k,v){this.attrs[k]=String(v);}
 getAttribute(k){return this.attrs[k];}
 append(...n){this.children.push(...n);}
 replaceChildren(...n){this.children=n;}
 addEventListener(t,f){(this.listeners[t]=this.listeners[t]||[]).push(f);}
 set textContent(v){this._text=String(v);this.children=[];}
 get textContent(){return this._text+this.children.map(c=>c.textContent).join('');}
 set innerHTML(v){throw new Error('innerHTML is not allowed');}
 fire(t){return Promise.all((this.listeners[t]||[]).map(f=>f()));}
}
const doc={createElement:t=>new Node(t),createElementNS:(ns,t)=>{const n=new Node(t);n.ns=ns;return n;}};
const all=(n,pred,out=[])=>{if(pred(n))out.push(n);n.children.forEach(c=>all(c,pred,out));return out;};
const byLabel=(root,label)=>all(root,n=>n.attrs['aria-label']===label)[0];
const regionBtn=(root,id)=>all(root,n=>n.tag==='button'&&n.attrs['data-region']===id)[0];
const zones={overview:['ha:f1'],'ha:f1':['room_a','room_b']};
const SVG=(body,vb='0 0 800 600')=>`<svg xmlns="http://www.w3.org/2000/svg" viewBox="${vb}">${body}</svg>`;
const REGIONS=SVG('<path id="lower" d="M80 60 H720 V540 H80 Z M240 180 V420 H480 V180 Z"/><path id="annex" d="M0 0 H80 V60 Z"/>');
const file=(type,size,name='f')=>({type,size,name,text:async()=>'x'});
function setup(extra={}){
 const root=new Node('div');
 const saved=[],uploads=[];
 const ed=dom.create({document:doc,root,zonesBySurface:zones,
  readText:async f=>f.svg,
  uploadImage:async f=>{uploads.push(f);return {ref:'/local/x/'+f.name+'.png',width:800,height:600};},
  save:async s=>{saved.push(JSON.parse(JSON.stringify(s)));},...extra});
 return {root,ed,saved,uploads};
}
const choose=(n,f)=>{n.files=[f];return n.fire('change');};
const pick=(n,value)=>{n.value=value;return n.fire('change');};

test('pure helpers: file gates and the config-changed detail',()=>{
 assert.equal(dom.checkImageFile(file('image/png',10)),null);
 for(const bad of [null,file('image/svg+xml',10),file('image/png',0),file('image/png',dom.MAX_IMAGE_BYTES+1),file('text/html',5)])assert.match(dom.checkImageFile(bad),/./);
 assert.equal(dom.checkSvgFile(file('image/svg+xml',10)),null);
 assert.match(dom.checkSvgFile(file('image/svg+xml',dom.MAX_SVG_BYTES+1)),/1 MiB/);assert.match(dom.checkSvgFile(null),/./);
 const geometry={geometry_version:1,surfaces:{}};
 assert.deepEqual(dom.configChanged({layout_version:2,zones:{}},geometry),{config:{layout_version:2,zones:{},geometry}});
 assert.deepEqual(dom.configChanged(null,geometry),{config:{geometry}});
});
test('initial render: controls disabled until a surface is chosen; status is a live region',()=>{
 const {root}=setup();
 assert.equal(byLabel(root,'Import SVG masks').disabled,true);assert.equal(byLabel(root,'Save').disabled,true);
 assert.equal(byLabel(root,'Undo').disabled,true);
 assert.equal(all(root,n=>n.attrs.role==='status')[0].textContent,'Ready.');
 assert.equal(all(root.children[0],n=>n.tag==='option').map(o=>o.attrs.value).join(),',overview,ha:f1');
});
test('import, select, assign and save: the whole flow through the DOM, then the saved geometry round-trips',async()=>{
 const {root,ed,saved,uploads}=setup();
 const surface=root.children[0];await pick(surface,'ha:f1');
 await choose(byLabel(root,'Background image'),file('image/png',1000,'plan'));
 assert.equal(uploads.length,1);assert.equal(ed.stored().surfaces['ha:f1'].image.ref,'/local/x/plan.png');
 const svgFile={...file('image/svg+xml',100),svg:REGIONS};
 await choose(byLabel(root,'Import SVG masks'),svgFile);
 assert.equal(all(root,n=>n.attrs.role==='status')[0].textContent,'Imported 2 regions.');
 assert.deepEqual(all(root,n=>n.tag==='button'&&n.attrs['data-region']).map(b=>b.attrs['data-region']),['lower','annex']);
 // not selected yet: cannot assign
 assert.equal(byLabel(root,'Bind selected region to').disabled,true);
 await regionBtn(root,'lower').fire('click');
 assert.equal(regionBtn(root,'lower').attrs['aria-pressed'],'true');
 const target=byLabel(root,'Bind selected region to');assert.equal(target.disabled,false);
 await pick(target,'room_a');
 assert.match(regionBtn(root,'lower').textContent,/bound to room_a/);
 assert.equal(byLabel(root,'Unbind region').disabled,false);
 // dirty -> save
 assert.equal(byLabel(root,'Save').disabled,false);
 await byLabel(root,'Save').fire('click');
 assert.equal(saved.length,1);assert.equal(saved[0].surfaces['ha:f1'].bindings.lower,'room_a');
 assert.equal(byLabel(root,'Save').disabled,true,'clean after a successful save');
 assert.equal(all(root,n=>n.attrs.role==='status')[0].textContent,'Saved.');
 // reload from what was saved
 const again=dom.create({document:doc,root:new Node('div'),zonesBySurface:zones,stored:saved[0]});
 assert.deepEqual(again.stored(),saved[0]);
});
test('a failed save keeps the edits and says so without echoing the error',async()=>{
 const {root,ed}=setup({save:async()=>{throw new Error('secret token abc');}});
 await pick(root.children[0],'ha:f1');
 await choose(byLabel(root,'Import SVG masks'),{...file('image/svg+xml',10),svg:SVG('<path id="a" d="M0 0 H80 V60 Z"/>')});
 await byLabel(root,'Save').fire('click');
 const text=all(root,n=>n.attrs.role==='status')[0].textContent;
 assert.match(text,/Saving failed/);assert.ok(!text.includes('secret'));
 assert.equal(byLabel(root,'Save').disabled,false,'still dirty');assert.equal(ed.view().dirty,true);
});
test('hostile or oversized files are refused before reading; a failed upload changes nothing',async()=>{
 let read=0;
 const {root,ed}=setup({readText:async()=>{read++;return '';},uploadImage:async()=>{throw new Error('boom');}});
 await pick(root.children[0],'ha:f1');
 const before=JSON.stringify(ed.stored());
 await choose(byLabel(root,'Import SVG masks'),file('image/svg+xml',dom.MAX_SVG_BYTES+1));
 assert.equal(read,0);assert.match(all(root,n=>n.attrs.role==='status')[0].textContent,/1 MiB/);
 await choose(byLabel(root,'Background image'),file('text/html',10));
 assert.match(all(root,n=>n.attrs.role==='status')[0].textContent,/PNG, JPEG or WebP/);
 await choose(byLabel(root,'Background image'),file('image/png',10));
 assert.match(all(root,n=>n.attrs.role==='status')[0].textContent,/Nothing was changed/);
 assert.equal(JSON.stringify(ed.stored()),before);
 // a rejected SVG shows every problem and leaves the configuration alone
 await choose(byLabel(root,'Import SVG masks'),{...file('image/svg+xml',50),svg:SVG('<script/><path id="a" d="M0 0 C1 1 2 2 3 3 Z"/>')});
 assert.equal(all(root,n=>n.attrs['data-code']).length>=1,true);assert.equal(JSON.stringify(ed.stored()),before);
 // no upload transport: the image control is disabled
 const none=setup({uploadImage:undefined});
 assert.equal(byLabel(none.root,'Background image').disabled,true);
});
test('an answer that arrives after the user moved on is dropped',async()=>{
 let release;const gate=new Promise(r=>{release=r;});
 const {root,ed}=setup({uploadImage:async()=>{await gate;return {ref:'/local/x/late.png',width:10,height:10};}});
 await pick(root.children[0],'ha:f1');
 const pending=choose(byLabel(root,'Background image'),file('image/png',10));
 assert.equal(byLabel(root,'Background image').disabled,true,'busy while uploading');
 ed.dispatch({type:'select_surface',surface:'overview'});
 release();await pending;
 assert.equal(ed.stored().surfaces['ha:f1'],undefined,'the late image was not applied to another surface');
});
test('alignment sliders preview live and commit one undoable step on change',async()=>{
 const {root,ed}=setup();
 await pick(root.children[0],'ha:f1');
 await choose(byLabel(root,'Background image'),file('image/png',10,'plan'));
 await choose(byLabel(root,'Import SVG masks'),{...file('image/svg+xml',10),svg:SVG('<path id="a" d="M0 0 H80 V60 Z"/>','0 0 100 100')});
 const zoom=byLabel(root,'Zoom');assert.equal(zoom.disabled,false);
 const image=()=>all(root,n=>n.tag==='image')[0];
 const w0=Number(image().attrs.width);
 zoom.value='2';await zoom.fire('input');
 assert.ok(Number(image().attrs.width)>w0,'preview follows the slider');assert.equal(ed.stored().surfaces['ha:f1'].alignment.zoom,1,'nothing committed yet');
 await zoom.fire('change');
 assert.equal(ed.stored().surfaces['ha:f1'].alignment.zoom,2);
 await byLabel(root,'Undo').fire('click');assert.equal(ed.stored().surfaces['ha:f1'].alignment.zoom,1);
 const pan=byLabel(root,'Pan horizontally');pan.value='0';await pan.fire('change');
 assert.equal(ed.stored().surfaces['ha:f1'].alignment.pan_x,0);
 await byLabel(root,'Reset alignment').fire('click');assert.equal(ed.stored().surfaces['ha:f1'].alignment.pan_x,0.5);
 // the stage has the reference aspect ratio; the image is never stretched: ratio of the placed image = source ratio
 const stage=all(root,n=>n.attrs.class==='stage')[0];assert.equal(stage.style.aspectRatio,'1');
 const im=image();assert.ok(Math.abs(Number(im.attrs.width)/Number(im.attrs.height)*1-800/600)<1e-9);
 // sliders are disabled without a reference canvas
 const bare=setup();await pick(bare.root.children[0],'ha:f1');
 assert.equal(byLabel(bare.root,'Zoom').disabled,true);
});
test('hover highlights in the preview; paths carry fill rule, state and click to select',async()=>{
 const {root,ed}=setup();
 await pick(root.children[0],'ha:f1');
 await choose(byLabel(root,'Background image'),file('image/png',10));
 await choose(byLabel(root,'Import SVG masks'),{...file('image/svg+xml',10),svg:REGIONS});
 const paths=()=>all(root,n=>n.tag==='path');
 assert.deepEqual(paths().map(p=>p.attrs['data-state']),['unbound','unbound']);
 assert.ok(paths().every(p=>p.attrs['fill-rule']==='evenodd'&&p.attrs['fill-opacity']==='0.34'&&/^[MLZ0-9. e-]+$/.test(p.attrs.d)));
 await regionBtn(root,'annex').fire('mouseenter');
 assert.deepEqual(paths().map(p=>p.attrs['data-state']),['unbound','highlighted']);
 await regionBtn(root,'annex').fire('mouseleave');
 assert.deepEqual(paths().map(p=>p.attrs['data-state']),['unbound','unbound']);
 await paths()[0].fire('click');
 assert.equal(ed.view().rows.find(r=>r.selected).id,'lower');
 // unbind, remove and keep-orphan text
 await pick(byLabel(root,'Bind selected region to'),'room_b');
 await byLabel(root,'Remove region').fire('click');
 assert.equal(all(root,n=>n.tag==='button'&&n.attrs['data-region']).length,1,'removing a region drops it from the list');
 assert.equal(all(root,n=>n.attrs.class==='orphans').length,0);
});
test('bindings that outlived their region are listed, not hidden',async()=>{
 const {root}=setup({stored:{geometry_version:1,surfaces:{'ha:f1':{bindings:{ghost:'room_a'}}}}});
 await pick(root.children[0],'ha:f1');
 assert.match(all(root,n=>n.attrs.class==='orphans')[0].textContent,/ghost → room_a/);
});
test('no markup is ever created from data: hostile ids and refs appear only as text or attributes',async()=>{
 const {root}=setup({stored:{geometry_version:1,surfaces:{'ha:f1':{regions:{'x"><img src=x onerror=1>':{fill_rule:'evenodd',rings:[[[0,0],[1,0],[1,1]]]}}}}},save:async()=>{}});
 await pick(root.children[0],'ha:f1');
 assert.equal(all(root,n=>n.tag==='img').length,0);
});
test('a late upload failure unlocks the current surface without overwriting its status',async()=>{
 let rejectUpload;
 const gate=new Promise((_,reject)=>{rejectUpload=reject;});
 const {root,ed}=setup({uploadImage:()=>gate});
 await pick(root.children[0],'ha:f1');
 const pending=choose(byLabel(root,'Background image'),file('image/png',10));
 ed.dispatch({type:'select_surface',surface:'overview'});
 const status=ed.view().status;
 rejectUpload(new Error('late failure'));
 await pending;
 assert.equal(root.children[0].disabled,false);
 assert.deepEqual(ed.view().status,status);
});
test('clicking the preview during save cannot invalidate the saved revision',async()=>{
 let finish;
 const gate=new Promise(resolve=>{finish=resolve;});
 const {root,ed}=setup({save:()=>gate});
 await pick(root.children[0],'ha:f1');
 await choose(byLabel(root,'Import SVG masks'),{...file('image/svg+xml',10),svg:REGIONS});
 const pending=byLabel(root,'Save').fire('click');
 await all(root,n=>n.tag==='path')[0].fire('click');
 finish();
 await pending;
 assert.equal(ed.view().dirty,false);
 assert.equal(byLabel(root,'Save').disabled,true);
});

function cardEditor(){
 const vm=require('node:vm'),fs=require('node:fs'),path=require('node:path');
 const filename=path.resolve(__dirname,'../../dist/ha/www/smarthome-climate.js');
 const tags=new Map(),events=[],requests=[];
 const sandbox={window:{},document:doc,customElements:{get:k=>tags.get(k),define:(k,v)=>tags.set(k,v)},
  HTMLElement:class extends Node{attachShadow(){return this.shadowRoot=new Node('shadow');}dispatchEvent(ev){events.push(ev);return true;}},
  CustomEvent:class{constructor(type,opts){Object.assign(this,{type},opts);}},
  FormData:class{append(k,v){this[k]=v;}},createImageBitmap:async()=>({width:800,height:600,close(){}})};
 sandbox.document={...doc,createElement:t=>{
  if(t==='canvas')return {getContext:()=>({beginPath(){},moveTo(){},lineTo(){},closePath(){},fill(rule){assert.equal(rule,'evenodd');},stroke(){}}),
   toBlob:done=>done({type:'image/png',size:128})};
  return tags.has(t)?new (tags.get(t))():doc.createElement(t);
 }};
 vm.runInNewContext(fs.readFileSync(filename,'utf8'),sandbox,{filename});
 const editor=tags.get('smarthome-climate-card').getConfigElement();
 const hass={floors:{f1:{floor_id:'f1',name:'Lower'}},areas:{room:{area_id:'room',floor_id:'f1',name:'Room'}},
  fetchWithAuth:async(url,options)=>{requests.push([url,options]);return {status:200,json:async()=>({id:'synthetic'})};}};
 return {editor,hass,events,requests};
}
test('bundled registry editor uploads only on confirmation and emits a complete card config',async()=>{
 const {editor,hass,events,requests}=cardEditor();
 const config={type:'custom:smarthome-climate-card',layout_version:2,zones:{room:{source:'pending'}}};
 editor.setConfig(config);editor.hass=hass;
 const root=editor.shadowRoot;
 await pick(byLabel(root,'Floor or overview'),'ha:f1');
 const image=file('image/png',42);
 await choose(byLabel(root,'Background image'),image);
 assert.equal(requests.length,0);
 const allow=byLabel(root,'Allow image upload');allow.checked=true;
 await choose(byLabel(root,'Background image'),image);
 assert.equal(requests[0][0],'/api/image/upload');
 assert.equal(requests[0][1].body.file,image);
 await choose(byLabel(root,'Import SVG masks'),{...file('image/svg+xml',80),text:async()=>REGIONS});
 await regionBtn(root,'lower').fire('click');
 await pick(byLabel(root,'Bind selected region to'),'room');
 editor.hass={...hass,states:{}};
 assert.equal(events.length,0);
 await byLabel(root,'Save').fire('click');
 assert.equal(events.length,1);
 const event=events[0],stored=event.detail.config;
 assert.ok(event.bubbles && event.composed && event.type==='config-changed');
 assert.equal(stored.geometry.surfaces['ha:f1'].image.ref,'/api/image/serve/synthetic/original');
 assert.equal(stored.geometry.surfaces['ha:f1'].bindings.lower,'room');
 assert.equal(stored.zones.room.source,'pending');assert.equal(config.geometry,undefined);
 editor.setConfig(stored);
 assert.equal(byLabel(root,'Save').disabled,true);
});
test('editor preserves legacy and unsupported layouts and rejects failed uploads',async()=>{
 const {editor,hass,events}=cardEditor();editor.hass=hass;
 editor.setConfig({zones:{}});
 assert.match(editor.shadowRoot.textContent,/legacy/i);
 editor.setConfig({layout_version:2,geometry:{geometry_version:9}});
 assert.match(editor.shadowRoot.textContent,/unsupported/i);
 editor.setConfig({layout_version:2});
 await pick(byLabel(editor.shadowRoot,'Floor or overview'),'ha:f1');
 byLabel(editor.shadowRoot,'Allow image upload').checked=true;
 for(const response of [{status:403},{status:200,json:async()=>({id:'../bad'})}]){
  hass.fetchWithAuth=async()=>response;
  await choose(byLabel(editor.shadowRoot,'Background image'),file('image/jpeg',30));
  assert.match(editor.shadowRoot.textContent,/Nothing was changed/);
 }
 assert.equal(events.length,0);
});

test('touch preview places markers, draws masks and holes, and preserves edits when HA refreshes',async()=>{
 const {editor,hass,events}=cardEditor();
 editor.hass=hass;editor.setConfig({layout_version:2});
 const root=editor.shadowRoot;
 const click=label=>byLabel(root,label).fire('click');
 await pick(byLabel(root,'Floor or overview'),'ha:f1');
 byLabel(root,'Allow image upload').checked=true;
 await choose(byLabel(root,'Background image'),file('image/png',42));
 assert.equal(all(root,n=>n.tag==='image').length,1);
 await pick(byLabel(root,'Edit area'),'room');
 function tap(x,y){
  const stage=byLabel(root,'Mask preview');
  stage.getBoundingClientRect=()=>({left:10,top:10,width:100,height:100});
  stage.listeners.click[0]({clientX:x+10,clientY:y+10});
 }
 await click('Place marker');tap(30,60);
 editor.hass={...hass,areas:{...hass.areas,more:{area_id:'other',name:'Other',floor_id:'f1'}}};
 await click('Draw mask');tap(5,5);tap(95,5);tap(95,95);tap(5,95);
 assert.equal(byLabel(root,'Save').disabled,true);
 await click('Finish polygon');
 await click('Add hole 1');tap(20,20);tap(40,20);tap(30,40);await click('Finish polygon');
 await click('Delete mask 1');await click('Undo');
 await click('Remove marker');await click('Undo');
 await click('Save');
 const stored=events[0].detail.config.geometry.surfaces['ha:f1'];
 assert.equal(stored.markers.room.join(), '0.3,0.6');
 assert.equal(stored.masks.room[0].holes[0].length,3);
});

test('draft points are reversible, invalid polygons cannot be saved and cancel restores the image',async()=>{
 const {root,ed}=setup();
 await pick(byLabel(root,'Floor or overview'),'ha:f1');
 await pick(byLabel(root,'Edit area'),'room_b');
 await byLabel(root,'Draw mask').fire('click');
 for(const x of [10,20,30]){
  const stage=byLabel(root,'Mask preview');
  stage.getBoundingClientRect=()=>({left:0,top:0,width:100,height:100});
  stage.listeners.click[0]({clientX:x,clientY:x});
 }
 await byLabel(root,'Finish polygon').fire('click');
 assert.equal(ed.view().status.ok,false);
 assert.equal(byLabel(root,'Save').disabled,true);
 await byLabel(root,'Undo point').fire('click');
 assert.equal(byLabel(root,'Finish polygon').disabled,true);
 await byLabel(root,'Cancel drawing').fire('click');
 assert.equal(ed.view().dirty,false);
 assert.equal(byLabel(root,'Draw mask').disabled,false);
});

test('SVG background uploads generated PNG pixels only and rejects unsafe artwork',async()=>{
 const {editor,hass,requests}=cardEditor();
 editor.hass=hass;editor.setConfig({layout_version:2});
 const root=editor.shadowRoot;
 await pick(byLabel(root,'Floor or overview'),'ha:f1');
 byLabel(root,'Allow image upload').checked=true;
 for(const text of ['<svg onload="bad"></svg>',REGIONS]){
  await choose(byLabel(root,'Background image'),{...file('image/svg+xml',200),text:async()=>text});
 }
 assert.equal(requests.length,1);
 assert.equal(requests[0][1].body.file.type,'image/png');
});

test('clearing an aligned background keeps the reference and can be undone',async()=>{
 const {root,ed}=setup();
 await pick(byLabel(root,'Floor or overview'),'ha:f1');
 await choose(byLabel(root,'Import SVG masks'),{...file('image/svg+xml',100),svg:REGIONS});
 await choose(byLabel(root,'Background image'),file('image/png',100,'test'));
 const before=ed.stored();
 await byLabel(root,'Clear background').fire('click');
 assert.equal(ed.view().background,null);
 assert.equal(ed.view().alignment.aspect_ratio,4/3);
 await byLabel(root,'Undo').fire('click');
 assert.deepEqual(ed.stored(),before);
});
