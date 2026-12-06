const {test}=require('node:test'),assert=require('node:assert/strict'),fs=require('node:fs'),vm=require('node:vm'),path=require('node:path');
const bundle=fs.readFileSync(path.resolve(__dirname,'../../dist/ha/www/smarthome-climate.js'),'utf8');
const sandbox={HTMLElement:class {},customElements:{get:()=>undefined,define(){}},window:{}};
vm.createContext(sandbox);
vm.runInContext(bundle,sandbox,{filename:path.resolve(__dirname,'../../dist/ha/www/smarthome-climate.js')});
vm.runInContext('globalThis.api={discoverLayout,registrySelections,geometryRegistry,geometryPath,geometryTarget,normalizeRegistryGeometry,SmartHomeClimateCard};',sandbox);
const {discoverLayout,registrySelections,geometryRegistry,geometryPath,geometryTarget,normalizeRegistryGeometry,SmartHomeClimateCard}=sandbox.api;
const ha={floors:{a:{floor_id:'a',name:'Lower',level:0},b:{floor_id:'b',name:'Upper',level:1}},areas:{room:{area_id:'room',name:'Room',floor_id:'a'},other:{area_id:'other',name:'Other',floor_id:'b'}},states:{'sensor.temp':{state:'0',attributes:{unit_of_measurement:'°C'}}}};
const floors=discoverLayout(ha);
const image={ref:'/local/example.png',width:800,height:400};
const square={outer:[[0,0],[1,0],[1,1],[0,1]],holes:[[[.2,.2],[.4,.2],[.4,.4],[.2,.4]]]};
const config={layout_version:2,zones:{room:{source:'live',entity:'sensor.temp'}},geometry:{geometry_version:1,surfaces:{overview:{image,markers:{'ha:a':[.5,.5],room:[0,1]},masks:{'ha:a':[square]}},'ha:a':{image,markers:{room:[.5,.5],other:[.8,.8]},masks:{room:[square]}},'ha:removed':{image,markers:{}}}}};
const plain=x=>JSON.parse(JSON.stringify(x));
test('registry mask targets distinguish floor means from zones and validate membership',()=>{
 const map=geometryRegistry(floors);
 assert.deepEqual(plain(map),{overview:['ha:a','ha:b','room','other'],'ha:a':['room'],'ha:b':['other']});
 const checked=normalizeRegistryGeometry(config.geometry,floors);
 assert.equal(checked.layout.surfaces.overview.markers['ha:a'][0],.5);
 assert.equal(checked.layout.surfaces['ha:a'].markers.other,undefined);
 assert.deepEqual(plain(checked.unknown),['ha:removed']);
 assert.equal(config.geometry.surfaces['ha:removed'].image.ref,image.ref);
});
test('runtime uses same normalized coordinates and explicit holes; no raw SVG markup',()=>{
 assert.equal(geometryPath(square,800,400),'M0 0 L800 0 L800 400 L0 400 Z M160 80 L320 80 L320 160 L160 160 Z');
 const bad=normalizeRegistryGeometry({geometry_version:1,surfaces:{overview:{image:{...image,ref:'https://bad.invalid/x'},masks:{'ha:a':[square]}}}},floors);
 assert.equal(bad.layout.surfaces.overview.image,null);
});
test('floor average and area display show zero and no data distinctly',()=>{
 const selections=registrySelections(config);
 assert.equal(geometryTarget('overview','ha:a',floors,selections,{},ha).value,0);
 const zone=geometryTarget('overview','room',floors,selections,{},ha);
 assert.equal(zone.value,0);assert.equal(zone.floor,'ha:a');assert.equal(zone.zone,'room');
 assert.equal(geometryTarget('ha:b','other',floors,selections,{},ha).value,null);
 assert.equal(geometryTarget('ha:b','room',floors,selections,{},ha),null);
});
function domNode(tag){
 return {tag,children:[],attrs:{},style:{},hidden:false,append(...items){this.children.push(...items)},replaceChildren(...items){this.children=items},setAttribute(k,v){this.attrs[k]=String(v)},removeAttribute(k){delete this.attrs[k]}};
}
test('renderer builds referenced image, masks below labels, zero value, keyboard navigation and no-data state',()=>{
 const card=Object.create(SmartHomeClimateCard.prototype);
 card.registry=true;card.floors=floors;card.floor='overview';card.selections=registrySelections(config);card.humidityEntities={};card._hass=ha;
 card.geometry=normalizeRegistryGeometry(config.geometry,floors);
 const nodes=new Map();card.shadowRoot={querySelector:k=>{if(!nodes.has(k))nodes.set(k,domNode(k));return nodes.get(k)}};
 const actions=[];card.showFloor=k=>{actions.push(k);card.floor=k;};card.select=id=>actions.push(id);
 sandbox.document={createElement:domNode,createElementNS:(_,tag)=>domNode(tag)};
 try{
   card.buildGeometry('overview');
   const stage=card.geometryStage, [img,svg,...markers]=stage.children;
   assert.equal(img.src,image.ref);assert.equal(stage.style.aspectRatio,'800 / 400');
   assert.equal(svg.tag,'svg');assert.equal(svg.children[0].attrs['fill-rule'],'evenodd');
   assert.equal(svg.children[0].attrs['fill-opacity'],'0.34');
   assert.equal(markers.length,2);
   const room=card.geometryEls.get('room').marker;
   assert.equal(room.value.textContent,'0,0°');assert.equal(room.button.style.left,'0%');assert.equal(room.button.style.top,'100%');
   card._hass={...ha,states:{}};
   card.updateGeometry('overview');
   assert.equal(room.value.textContent,'—');
   assert.equal(svg.children[0].attrs['fill-opacity'],'0');
   svg.children[0].onkeydown({key:'Enter',preventDefault(){}});
   assert.deepEqual(actions,['ha:a']);
   card.floor='overview';room.button.onclick();
   assert.deepEqual(actions,['ha:a','ha:a','room']);
   card.floor='overview';img.onerror();
   assert.equal(stage.hidden,true);
   assert.match(nodes.get('#registry-empty').textContent,/Image could not be loaded/);
   card.geometryStage=null;nodes.get('#registry-empty').textContent='new tab';img.onerror();
   assert.equal(nodes.get('#registry-empty').textContent,'new tab');
 }finally{delete sandbox.document;}
});
test('registry changes revalidate geometry without deleting the stored configuration',()=>{
 const card=Object.create(SmartHomeClimateCard.prototype);card.render=()=>{};card.update=()=>{};card.historyRequest=0;
 card._hass=ha;card.setConfig(config);
 assert.ok(card.geometry.layout.surfaces['ha:a']);
 card.hass={...ha,floors:{b:ha.floors.b}};
 assert.equal(card.geometry.layout.surfaces['ha:a'],undefined);
 assert.ok(card.config.geometry.surfaces['ha:a']);
 card.hass=ha;
 assert.ok(card.geometry.layout.surfaces['ha:a'].image);
});
test('imported compound paths render holes and disjoint regions as one mask per SVG ID, share live bindings, and hide unbound masks',()=>{
 const card=Object.create(SmartHomeClimateCard.prototype);
 const rings=[square.outer,...square.holes,[[.6,.6],[.8,.6],[.8,.8],[.6,.8]]];
 const imported={fill_rule:'evenodd',rings};
 const cfg=plain(config);
 cfg.geometry.surfaces.overview.regions={building:imported,extension:imported,unbound:imported,orphan:imported};
 cfg.geometry.surfaces.overview.bindings={building:'ha:a',extension:'ha:a',orphan:'missing'};
 card.registry=true;card.floors=floors;card.floor='overview';card.selections=registrySelections(cfg);card.humidityEntities={};card._hass=ha;
 card.geometry=normalizeRegistryGeometry(cfg.geometry,floors);
 const nodes=new Map();card.shadowRoot={querySelector:k=>{if(!nodes.has(k))nodes.set(k,domNode(k));return nodes.get(k)}};
 const actions=[];card.showFloor=k=>{actions.push(k);card.floor=k};card.select=id=>actions.push(id);
 sandbox.document={createElement:domNode,createElementNS:(_,tag)=>domNode(tag)};
 try{
   card.buildGeometry('overview');
   const svg=card.geometryStage.children[1];
   assert.equal(svg.children.length,3);
   const paths=card.geometryEls.get('ha:a').paths;
   assert.equal(paths.length,3);
   assert.equal(paths[1].attrs.d,'M0 0 L800 0 L800 400 L0 400 Z M160 80 L320 80 L320 160 L160 160 Z M480 240 L640 240 L640 320 L480 320 Z');
   assert.equal(paths[1].attrs['fill-rule'],'evenodd');
   assert.equal(paths[1].attrs['fill-opacity'],'0.34');
   paths[1].onclick();assert.deepEqual(actions,['ha:a']);
   card._hass={...ha,states:{}};card.updateGeometry('overview');
   assert.equal(paths[1].attrs['fill-opacity'],'0');
   assert.equal(cfg.geometry.surfaces.overview.bindings.orphan,'missing');
 }finally{delete sandbox.document;}
});

test('runtime clips the uniformly scaled background against a fixed reference canvas and mask coordinates',()=>{
 const cfg=plain(config);
 cfg.geometry.surfaces.overview.alignment={aspect_ratio:1,zoom:1,pan_x:.25,pan_y:.5};
 const card=Object.create(SmartHomeClimateCard.prototype);
 card.registry=true;card.floors=floors;card.floor='overview';card.selections=registrySelections(cfg);card.humidityEntities={};card._hass=ha;
 card.geometry=normalizeRegistryGeometry(cfg.geometry,floors);
 const nodes=new Map();card.shadowRoot={querySelector:k=>{if(!nodes.has(k))nodes.set(k,domNode(k));return nodes.get(k)}};
 sandbox.document={createElement:domNode,createElementNS:(_,tag)=>domNode(tag)};
 try{
  card.buildGeometry('overview');
  const stage=card.geometryStage,[img,svg]=stage.children;
  assert.equal(stage.style.aspectRatio,'1 / 1');
  assert.equal(img.width,800);assert.equal(img.height,400);
  assert.equal(img.style.position,'absolute');assert.equal(img.style.width,'200%');assert.equal(img.style.height,'100%');
  assert.equal(img.style.left,'-25%');assert.equal(img.style.top,'0%');
  assert.equal(svg.attrs.viewBox,'0 0 1 1');
  assert.equal(geometryPath({rings:[[[0,0],[4e-7,0],[4e-7,1],[0,1]]]},1,1),'M0 0 L4e-7 0 L4e-7 1 L0 1 Z');
  assert.equal(svg.children[0].attrs.d,'M0 0 L1 0 L1 1 L0 1 Z M0.2 0.2 L0.4 0.2 L0.4 0.4 L0.2 0.4 Z');
  img.naturalWidth=800;img.naturalHeight=400;img.onload();assert.notEqual(stage.hidden,true);
  img.naturalWidth=799;img.naturalHeight=400;img.onload();assert.equal(stage.hidden,true,'wrong actual dimensions must fail closed');
 }finally{delete sandbox.document;}
});
