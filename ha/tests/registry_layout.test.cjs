const {test}=require('node:test');
const assert=require('node:assert/strict'),fs=require('node:fs'),vm=require('node:vm'),path=require('node:path');
const bundle=fs.readFileSync(path.resolve(__dirname,'../../dist/ha/www/smarthome-climate.js'),'utf8');
const sandbox={HTMLElement:class {},customElements:{get:()=>undefined,define(){}},window:{}};
vm.createContext(sandbox);
vm.runInContext(bundle,sandbox,{filename:path.resolve(__dirname,'../../dist/ha/www/smarthome-climate.js')});
vm.runInContext('globalThis.api={discoverLayout,registryMode,registrySelections,overviewSummary,overviewSeries,SmartHomeClimateCard};',sandbox);
const {discoverLayout,registryMode,registrySelections,overviewSummary,overviewSeries,SmartHomeClimateCard}=sandbox.api;
const ha={floors:{upper:{floor_id:'upper',name:'Upper',level:1},lower:{floor_id:'lower',name:'Basement',level:-1},main:{floor_id:'main',name:'Main',level:0}},areas:{room:{area_id:'room',name:'Room',floor_id:'main'},attic:{area_id:'attic',name:'Attic',floor_id:'upper'},unassigned:{area_id:'unassigned',name:'Other'}}};
test('clean start is registry mode, legacy config is retained',()=>{
 assert.equal(registryMode({}),true);
 assert.equal(registryMode({zones:{}}),false);
 assert.equal(registryMode({layout_version:2,zones:{}}),true);
 assert.equal(SmartHomeClimateCard.getStubConfig().layout_version,2);
 assert.throws(()=>registryMode({layout_version:99}));
});
test('floor registry dynamically enumerates ordered stable IDs; areas are suggestions, not guessed sensors',()=>{
 const floors=discoverLayout(ha);
 assert.deepEqual(Object.keys(floors),['ha:lower','ha:main','ha:upper']);
 assert.equal(floors['ha:main'].zones[0].id,'room');
 assert.equal(floors['ha:lower'].zones.length,0);
 assert.equal(Object.keys(discoverLayout({})).length,0);
 const changed=discoverLayout({...ha,floors:{...ha.floors,main:{...ha.floors.main,name:'Renamed'}}});
 assert.equal(changed['ha:main'].label,'Renamed');
 assert.deepEqual(Object.keys(discoverLayout({...ha,floors:{upper:ha.floors.upper}})),['ha:upper']);
});
test('explicit bindings preserve orphan settings and reject ambiguous data',()=>{
 const config={layout_version:2,zones:{room:{source:'live',entity:'sensor.temperature'},orphan:{source:'pending'}}};
 const selections=registrySelections(config);
 assert.equal(selections.room.entity,'sensor.temperature');
 assert.equal(selections.orphan.source,'pending');
 assert.throws(()=>registrySelections({layout_version:2,zones:{room:{source:'demo'}}}));
 assert.throws(()=>registrySelections({layout_version:2,entities:{room:'sensor.temperature'}}));
 assert.throws(()=>registrySelections({layout_version:2,zones:{room:{source:'live',entity:'switch.bad'}}}));
 assert.equal(Object.keys(registrySelections({layout_version:2})).length,0);
});
test('arbitrary floor statistics and history use only explicitly bound live sensors',()=>{
 const floors=discoverLayout(ha), selections=registrySelections({layout_version:2,zones:{room:{source:'live',entity:'sensor.temperature'}}});
 const h={states:{'sensor.temperature':{state:'0',attributes:{unit_of_measurement:'°C'}}}};
 assert.equal(overviewSummary('ha:main',selections,h,floors).avg,0);
 assert.equal(overviewSummary('ha:upper',selections,h,floors).avg,null);
 const start=Date.parse('2026-01-01T00:00:00Z'),end=start+3600000;
 const result=overviewSeries([[{entity_id:'sensor.temperature',state:'0',last_updated:new Date(start).toISOString(),attributes:{unit_of_measurement:'°C'}}]],selections,start,end,'°C',floors);
 assert.deepEqual(Object.keys(result),Object.keys(floors));
 assert.equal(result['ha:main'][0].actual,0);
 assert.equal(result['ha:upper'][0].actual,null);
});
test('registry refresh retains active floor when possible, invalidates removed floors and keeps bindings',()=>{
 const card=Object.create(SmartHomeClimateCard.prototype);
 let renders=0,updates=0;
 card.render=()=>renders++;card.update=()=>updates++;card.historyRequest=0;
 card.setConfig({layout_version:2,zones:{room:{source:'live',entity:'sensor.temperature'}}});
 assert.equal(card.floor,'overview');
 card.hass=ha;assert.equal(renders,2);
 card.floor='ha:main';card.hass={...ha,states:{}};assert.equal(updates,1);
 card.hass={states:{}};assert.equal(card.floor,'ha:main');
 card.hass={...ha,floors:{upper:ha.floors.upper,main:{...ha.floors.main,name:'New name'}}};
 assert.equal(card.floor,'ha:main');assert.equal(card.floors['ha:main'].label,'New name');
 card.hass={...ha,floors:{upper:ha.floors.upper}};
 assert.equal(card.floor,'overview');assert.equal(card.selections.room.entity,'sensor.temperature');
});
test('clean floor without geometry renders pending and live rows without SVG or guessed entities',()=>{
 const node=()=>({textContent:'',hidden:false,style:{},children:[],setAttribute(){},append(...x){this.children.push(...x)},replaceChildren(){this.children=[]}});
 const map=node();map.querySelector=()=>null;
 const rows=node();
 const data={...ha,areas:{...ha.areas,unbound:{area_id:'unbound',floor_id:'main',name:'Unbound'}}};
 const card=Object.create(SmartHomeClimateCard.prototype);
 card.registry=true;card.floors=discoverLayout(data);card.floor='ha:main';
 card.selections=registrySelections({zones:{room:{source:'live',entity:'sensor.temperature'}}});
 card.shadowRoot={querySelector:k=>k==='.map-wrap'?map:rows};
 card.update=()=>{};sandbox.document={createElement:node};
 try{
  card.buildFloor();
  assert.equal(card.mode,'list');assert.equal(rows.children.length,2);
  assert.equal(card.zoneEls.get('room').btn.disabled,false);
  assert.equal(card.zoneEls.get('unbound').btn.disabled,true);
  assert.equal(card.zoneEls.get('room').area,null);
 }finally{delete sandbox.document}
});
test('dynamic tab labels are escaped and overview is first even without art',()=>{
 const card=Object.create(SmartHomeClimateCard.prototype);
 card.registry=true;card.config={layout_version:2};card.floor='overview';
 card.floors=discoverLayout({floors:{x:{floor_id:'x',name:'<script>',level:0}}});card.floorKeys=Object.keys(card.floors);
 card.shadowRoot={innerHTML:'',querySelectorAll:()=>[],querySelector:()=>({})};
 card.showFloor=()=>{};card.render();
 assert.match(card.shadowRoot.innerHTML,/data-floor="overview">Overview<\/button><button data-floor="ha:x">&lt;script&gt;/);
 assert.doesNotMatch(card.shadowRoot.innerHTML,/data-floor="ha:x"><script>/);
});
