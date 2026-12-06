const { test } = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');
const bundle = fs.readFileSync(process.env.CLIMATE_BUNDLE || path.resolve(__dirname,'../../dist/ha/www/smarthome-climate.js'),'utf8');
const sandbox = {HTMLElement:class {},customElements:{get:()=>undefined,define(){}},window:{}};
vm.createContext(sandbox);
vm.runInContext(bundle,sandbox,{filename:process.env.CLIMATE_BUNDLE || path.resolve(__dirname,'../../dist/ha/www/smarthome-climate.js')});
vm.runInContext('globalThis.api={FLOORS,zoneConfig,reading,statistics,statusStyle,zonePresentation,distributionStats,floorDistributions,distributionLayout,distributionMarkup,humidityConfig,humidityPercent,roomHumidity,setMapMeasurements,SmartHomeClimateCard};',sandbox);
const {FLOORS,zoneConfig,reading,statistics,statusStyle,zonePresentation,distributionStats,floorDistributions,distributionLayout,distributionMarkup,humidityConfig,humidityPercent,roomHumidity,setMapMeasurements,SmartHomeClimateCard}=sandbox.api;
const a=FLOORS.ground.zones[0],b=FLOORS.ground.zones[1],c=FLOORS.first.zones[0],d=FLOORS.first.zones[1];
const entity='climate.mock_thermostat', another='climate.mock_other';
const hass=(entries,unit='°C')=>({states:entries,config:{unit_system:{temperature:unit}}});
const climate=(state='off',value=21.2,attrs={})=>({entity_id:entity,state,attributes:{current_temperature:value,temperature:23,hvac_action:'idle',...attrs}});
const map=(...ids)=>zoneConfig({zones:Object.fromEntries(ids.map(id=>[id,{source:'live',entity}]))});
const plain=x=>JSON.parse(JSON.stringify(x));

test('legacy demo and legacy entities still work, missing legacy mappings stay pending',()=>{
  assert.equal(reading(a,zoneConfig({demo:true}),null).status,'demo');
  assert.equal(reading(a,zoneConfig({demo:true}),null).value,a.demo);
  const z=zoneConfig({demo:false,entities:{[a.id]:entity}});
  assert.equal(reading(a,z,hass({[entity]:climate()})).status,'live');
  assert.equal(reading(b,z,null).status,'pending');
  assert.equal(reading(a,zoneConfig({demo:true,entities:{[a.id]:entity}}),null).status,'demo');
});
test('explicit mixed configuration overrides global demo without silent fallback',()=>{
  const z=zoneConfig({demo:true,zones:{[a.id]:{source:'live',entity},[b.id]:{source:'demo'},[c.id]:{source:'pending'}}});
  const h=hass({[entity]:climate()});
  assert.equal(reading(a,z,h).status,'live');
  assert.equal(reading(b,z,h).status,'demo');
  for(const zone of [c,d]){assert.equal(reading(zone,z,h).status,'pending');assert.equal(reading(zone,z,h).value,null);}
  assert.equal(reading(a,z,null).status,'unavailable');
  assert.equal(reading(a,zoneConfig({demo:true,zones:{}}),h).status,'pending');
});
test('N:1 across floors; off mode is valid; readings update without rebinding',()=>{
  const z=map(a.id,b.id,c.id),h=hass({[entity]:climate()});
  for(const zone of [a,b,c]){
    const r=reading(zone,z,h);
    assert.equal(r.status,'live');assert.equal(r.value,21.2);assert.equal(r.target,23);assert.equal(r.mode,'off');assert.equal(r.action,'idle');
  }
  h.states[entity]=climate('heat',24,{hvac_action:'heating',temperature:25});
  for(const zone of [a,b,c]){const r=reading(zone,z,h);assert.equal(r.value,24);assert.equal(r.target,25);assert.equal(r.mode,'heat');assert.equal(r.action,'heating');}
});
test('missing/unknown/unavailable/invalid readings are not simulated',()=>{
  const z=map(a.id);
  for(const state of [undefined,climate('unavailable',25),climate('unknown',25),climate('heat',null),climate('heat',''),climate('heat',true),climate('heat','garbage'),climate('heat',Infinity),climate('heat',23,{temperature_unit:'K'})]){
    const r=reading(a,z,hass({[entity]:state}));
    assert.equal(r.status,'unavailable');assert.equal(r.value,null);assert.equal(r.entity,entity);
  }
  assert.notDeepEqual(plain(statusStyle(reading(a,z,null))),plain(statusStyle(reading(a,zoneConfig({}),null))));
});
test('Fahrenheit ambient and setpoint conversion; sensor backwards compatibility',()=>{
 const z=map(a.id), r=reading(a,z,hass({[entity]:climate('cool',68,{temperature:77,hvac_action:'idle'})},'°F'));
 assert.equal(r.value,20);assert.equal(r.target,25);assert.equal(r.mode,'cool');assert.equal(r.action,'idle');
 const sensor='sensor.mock_temp';
 const rz=zoneConfig({entities:{[a.id]:sensor}});
 assert.equal(reading(a,rz,hass({[sensor]:{state:'72',attributes:{unit_of_measurement:'°F'}}})).value,(72-32)*5/9);
});
test('statistics exclude unmapped/unavailable, separate demo, deduplicate live sources',()=>{
 const z=zoneConfig({zones:{[a.id]:{source:'live',entity},[b.id]:{source:'live',entity},[c.id]:{source:'demo'},[d.id]:{source:'live',entity:another}}});
 const h=hass({[entity]:climate('heat',20),[another]:climate('off',26)});
 const s=statistics([a,b,c,d].map(zone=>reading(zone,z,h)));
 assert.deepEqual(plain(s.live),{count:2,avg:23,min:20,max:26});
 assert.deepEqual(plain(s.demo),{count:1,avg:c.demo,min:c.demo,max:c.demo});
 assert.deepEqual(plain(statistics([]).live),{count:0,avg:null,min:null,max:null});
});
test('reject invalid sources, unrecognized zones, bad IDs and conflicting formats',()=>{
 for(const config of [{zones:null},{zones:[]},{zones:{'invalid.room':{source:'pending'}}},{zones:{[a.id]:{source:'fake'}}},{zones:{[a.id]:{source:'live'}}},{zones:{[a.id]:{source:'live',entity:'switch.mock'}}},{zones:{[a.id]:{source:'demo',entity}}},{zones:{},entities:{}},{entities:{[a.id]:42}}]){
   assert.throws(()=>zoneConfig(config));
 }
});
test('selected-zone details are read-only; no HA control-dialog or service entrypoint',()=>{
 assert.equal(typeof SmartHomeClimateCard.prototype.details,'undefined');
 assert.doesNotMatch(bundle,/hass-more-info|callService\s*\(|call_service/);
});

test('unmapped rooms have no temperature text, neutral fill, no measurement row',()=>{
 const r=reading(b,map(a.id),hass({[entity]:climate('heat',22.4)}));
 const v=zonePresentation(r);
 assert.equal(v.mapped,false);assert.equal(v.temperatureText,'');
 assert.equal(v.colors[0],zonePresentation(reading(a,map(a.id),null)).colors[0]);
 const live=zonePresentation(reading(a,map(a.id),hass({[entity]:climate('off',22.4)})));
 assert.equal(live.mapped,true);assert.equal(live.temperatureText,'22,4°');
 assert.notEqual(live.colors[0],v.colors[0]);
 const unavailable=zonePresentation(reading(a,map(a.id),null));
 assert.equal(unavailable.mapped,true);assert.equal(unavailable.temperatureText,'!');
});
test('future expansion is explicit; a shared thermostat never colors an unmapped neighbor',()=>{
 const h=hass({[entity]:climate('heat',24)});
 const before=map(a.id),after=map(a.id,b.id);
 assert.equal(zonePresentation(reading(b,before,h)).temperatureText,'');
 assert.equal(zonePresentation(reading(b,after,h)).temperatureText,'24,0°');
 assert.equal(statistics([reading(a,after,h),reading(b,after,h)]).live.count,1);
});

test('buildFloor removes unbound temperature and interactivity; renders only mapped measurement buttons',()=>{
 const nodes=new Map();
 const elem=()=>({textContent:'—',attrs:{role:'button',tabindex:'0','aria-label':'room',x:'140',y:'175'},children:[],getAttribute(k){return this.attrs[k]},setAttribute(k,v){this.attrs[k]=String(v)},removeAttribute(k){delete this.attrs[k]},append(...x){this.children.push(...x)},after(...x){this.siblings=x},replaceChildren(){this.children=[]}});
 const mapEl={querySelector(key){if(!nodes.has(key)){const el=elem();const classes=new Set(['room-label']);el.previousElementSibling={classList:{contains:k=>classes.has(k),toggle(k,v){if(v)classes.add(k);else classes.delete(k)}}};nodes.set(key,el);}return nodes.get(key)}};
 const rows=elem();
 sandbox.document={createElement:elem,createElementNS:elem};
 const fake={floor:'ground',floors:FLOORS,selections:map(a.id),shadowRoot:{querySelector(k){return k==='.map-wrap'?mapEl:rows}},update(){},select(){}};
 SmartHomeClimateCard.prototype.buildFloor.call(fake);
 assert.equal(rows.children.length,1);
 const pending=fake.zoneEls.get(b.id);
 assert.equal(pending.temp.textContent,'');
 assert.equal(pending.area.attrs.role,undefined);
 assert.equal(pending.area.attrs.tabindex,undefined);
 assert.equal(pending.area.onclick,undefined);
 assert.equal(pending.btn,undefined);
 assert.equal(typeof fake.zoneEls.get(a.id).area.onclick,'function');
 assert.equal(fake.zoneEls.get(a.id).temp.siblings.length,3);
 assert.equal(pending.temp.siblings,undefined);
 assert.equal(fake.zoneEls.get(a.id).temp.previousElementSibling.classList.contains('measured-label'),true);
 assert.equal(pending.temp.previousElementSibling.classList.contains('measured-label'),false);
 delete sandbox.document;
});

test('humidity valid percent only; attributes and explicit companion sensor',()=>{
 const z=map(a.id),s='sensor.test_humidity',h=hass({[entity]:climate('off',21,{current_humidity:48.2,humidity:52}),[s]:{state:'64',attributes:{unit_of_measurement:'%'}}});
 const r=reading(a,z,h);
 assert.equal(roomHumidity(a,r,z,humidityConfig(),h),48.2);
 assert.equal(roomHumidity(a,r,z,humidityConfig({[a.id]:s}),h),64);
 for(const value of [null,undefined,'',true,'unknown','unavailable',-1,101,Infinity])assert.equal(humidityPercent(value),null);
 assert.equal(humidityPercent(0),0);
 h.states[s].state='unavailable';
 assert.equal(roomHumidity(a,r,z,humidityConfig({[a.id]:s}),h),null);
 h.states[s]={state:'60',attributes:{unit_of_measurement:'°C'}};
 assert.equal(roomHumidity(a,r,z,humidityConfig({[a.id]:s}),h),null);
 assert.throws(()=>humidityConfig({[a.id]:'switch.bad'}));
 assert.throws(()=>humidityConfig({'unknown.zone':s}));
});
test('no fake humidity for unbound, demo, unavailable or shared thermostat rooms',()=>{
 const z=map(a.id,b.id),h=hass({[entity]:climate('off',21,{current_humidity:50})});
 for(const zone of [a,b,c])assert.equal(roomHumidity(zone,reading(zone,z,h),z,humidityConfig(),h),null);
 assert.equal(roomHumidity(a,reading(a,zoneConfig({demo:true}),h),zoneConfig({demo:true}),humidityConfig(),h),null);
 h.states[entity].state='unavailable';
 assert.equal(roomHumidity(a,reading(a,z,h),z,humidityConfig(),h),null);
});
test('map measurement labels toggle independently and hide unavailable humidity',()=>{
 const el=()=>({attrs:{},setAttribute(k,v){this.attrs[k]=v}});
 const labels={icon:el(),drop:el(),humidity:el()};
 setMapMeasurements(labels,{status:'live'},0,'blue');
 assert.equal(labels.icon.attrs.display,'inline');
 assert.equal(labels.humidity.textContent,'0%');
 setMapMeasurements(labels,{status:'live'},null,'blue');
 assert.equal(labels.icon.attrs.display,'inline');assert.equal(labels.drop.attrs.display,'none');assert.equal(labels.humidity.textContent,'');
 setMapMeasurements(labels,{status:'unavailable'},45,'red');
 assert.equal(labels.icon.attrs.display,'none');assert.equal(labels.humidity.attrs.display,'none');
});
test('click selected zone again or close button invalidates history and hides details',()=>{
 const p=SmartHomeClimateCard.prototype;
 let updates=0,loads=0;
 const fake={selected:null,selections:map(a.id,b.id),historyRequest:0,invalidateHistory:p.invalidateHistory,closeDetails:p.closeDetails,update(){updates++},loadHistory(){loads++},shadowRoot:{querySelector(){return null}}};
 p.select.call(fake,a.id);assert.equal(fake.selected,a.id);assert.equal(loads,1);
 p.select.call(fake,a.id);assert.equal(fake.selected,null);assert.equal(loads,1);assert.equal(fake.historyRequest,2);
 p.select.call(fake,b.id);p.closeDetails.call(fake);assert.equal(fake.selected,null);assert.equal(loads,2);assert.equal(fake.historyRequest,4);
 p.select.call(fake,c.id);assert.equal(fake.selected,null);assert.equal(updates,4);
});
test('list mode shows measurement section before selected details and hides map/legend',()=>{
 const nodes=new Map();
 const node=()=>({hidden:false,attrs:{},style:{},classList:{toggle(){}},setAttribute(k,v){this.attrs[k]=v}});
 const q=k=>{if(!nodes.has(k))nodes.set(k,node());return nodes.get(k);};
 const p=SmartHomeClimateCard.prototype;
 const fake={floor:'ground',floors:FLOORS,mode:'list',selected:null,zoneEls:new Map(),selections:map(a.id),humidityEntities:humidityConfig(),_hass:hass({[entity]:climate()}),shadowRoot:{querySelector:q,querySelectorAll(){return []}},reading(zone){return reading(zone,this.selections,this._hass)}};
 for(const zone of FLOORS.ground.zones)fake.zoneEls.set(zone.id,{area:node(),temp:node(),btn:node(),val:node(),src:node(),humid:node(),icon:node(),drop:node(),humidity:node()});
 p.update.call(fake);
 assert.equal(q('#measurement-list').hidden,false);assert.equal(q('.map-wrap').hidden,true);assert.equal(q('.legend').hidden,true);assert.equal(q('.status-key').hidden,true);
 fake.mode='map';p.update.call(fake);
 assert.equal(q('#measurement-list').hidden,true);assert.equal(q('.map-wrap').hidden,false);
 assert.ok(bundle.indexOf('id="measurement-list"')<bundle.indexOf('<div class="selection" hidden>'));
 assert.match(bundle,/id="close-details"/);
});

test('population sigma, empty and singleton distributions',()=>{
 const p=values=>values.map((value,i)=>({value,id:String(i),label:'R'+i,names:['Room '+i]}));
 const s=distributionStats(p([13.5,14.2,13.7]));
 assert.ok(Math.abs(s.avg-13.8)<1e-12);
 assert.ok(Math.abs(s.sigma-Math.sqrt(.26/3))<1e-12);
 assert.equal(distributionStats(p([58])).sigma,0);
 assert.equal(distributionStats([]).sigma,null);
 assert.equal(distributionStats([]).avg,null);
 assert.equal(distributionLayout(distributionStats([]),'temperature'),null);
});
test('separate live temperature and humidity identities and availability; demo not mixed',()=>{
 const sensor='sensor.test_humidity',sensor2='sensor.other_humidity';
 const z=zoneConfig({zones:{[a.id]:{source:'live',entity},[b.id]:{source:'live',entity},[c.id]:{source:'live',entity:another},[d.id]:{source:'demo'}}});
 const h=hass({[entity]:climate('off',21),[another]:climate('unavailable',23),[sensor]:{state:'57',attributes:{unit_of_measurement:'%'}},[sensor2]:{state:'59',attributes:{unit_of_measurement:'%'}}});
 const humid=humidityConfig({[a.id]:sensor,[b.id]:sensor,[c.id]:sensor2});
 const zones=[a,b,c,d],s=floorDistributions(zones,zones.map(zone=>reading(zone,z,h)),z,humid,h);
 assert.equal(s.live.temperature.count,1);assert.equal(s.live.temperature.avg,21);
 assert.equal(s.live.temperature.points[0].names.length,2);
 assert.equal(s.live.humidity.count,2);assert.equal(s.live.humidity.avg,58);assert.equal(s.live.humidity.sigma,1);
 assert.equal(s.demo.temperature.count,1);assert.equal(s.demo.humidity.count,0);
 h.states[sensor2].state='unavailable';
 assert.equal(floorDistributions(zones,zones.map(zone=>reading(zone,z,h)),z,humid,h).live.humidity.count,1);
});
test('dynamic axis positions and shaded band use actual population statistics',()=>{
 const points=[13.5,13.7,14.2].map((value,i)=>({value,id:String(i),label:'Room'+i,names:['Room '+i]}));
 const s=distributionStats(points),l=distributionLayout(s,'temperature');
 assert.ok(l.low<13.5&&l.high>14.2);
 assert.ok(Math.abs(l.meanX-90)<1e-9);
 const x=v=>24+(v-l.low)/(l.high-l.low)*132;
 assert.ok(Math.abs(l.bandStart-x(s.avg-s.sigma))<1e-9);
 assert.ok(Math.abs(l.bandEnd-x(s.avg+s.sigma))<1e-9);
 for(const p of l.points)assert.ok(Math.abs(p.x-x(p.value))<1e-9);
 assert.ok(l.bandEnd>l.bandStart);
});
test('identical and clustered readings retain all labels, no same-lane overlap',()=>{
 const points=Array.from({length:11},(_,i)=>({value:i===10?55.0001:55,id:String(i),label:'Room '+i,names:['Room '+i]}));
 const l=distributionLayout(distributionStats(points),'humidity');
 assert.equal(l.points.length,11);
 for(const a of l.points){
   assert.ok(a.labelX>=4&&a.labelX<=176&&a.y<l.axis);
   for(const b of l.points)if(a!==b&&a.lane===b.lane)assert.ok(a.interval[1]<=b.interval[0]||b.interval[1]<=a.interval[0]);
 }
 const same=distributionLayout(distributionStats(points.map(p=>({...p,value:55}))),'humidity');
 assert.equal(same.bandStart,same.bandEnd);assert.ok(same.points.every(p=>p.x===same.meanX));
 assert.ok(Number.isFinite(same.height));
 for(const v of [0,100]){
   const bound=distributionLayout(distributionStats([{...points[0],value:v}]),'humidity');
   assert.ok(bound.low>=0&&bound.high<=100&&bound.high>bound.low);
 }
});
test('compact cards contain room labels, escaped source names, plus-minus units and empty states',()=>{
 const stats=distributionStats([{id:'sensor.a',value:57,label:'A < B',names:['A & B']},{id:'sensor.b',value:59,label:'B',names:['B']}]);
 const html=distributionMarkup(stats,'humidity');
 assert.match(html,/58%/);assert.match(html,/±1,00%/);assert.match(html,/A &lt; B/);assert.match(html,/A &amp; B/);
 assert.match(html,/distribution-room-label/);assert.match(html,/stroke-dasharray="3 3"/);
 assert.match(distributionMarkup(distributionStats([]),'humidity'),/Nema mjerenja/);
 assert.doesNotMatch(bundle,/Najhladnije|Najtoplije/);
 assert.match(bundle,/grid-template-columns:repeat\(2,minmax\(0,1fr\)\)/);
});

test('max-deviation zoom: tight and wide clusters both use 10 percent padding',()=>{
 const p=values=>values.map((value,i)=>({value,id:String(i),label:'R'+i,names:['Room '+i]}));
 for(const [kind,values] of [['temperature',[14.06,14.08,14.10,14.12,14.14]],['humidity',[57.5,58.1,59.4]],['temperature',[11,20,20,29]],['temperature',[14.2,14.2,14.3]]]){
   const stats=distributionStats(p(values)),l=distributionLayout(stats,kind);
   const d=Math.max(...values.map(v=>Math.abs(v-stats.avg)));
   assert.ok(Math.abs(l.high-stats.avg-1.1*d)<1e-10);
   assert.ok(Math.abs(stats.avg-l.low-1.1*d)<1e-10);
   assert.ok(Math.abs(l.meanX-90)<1e-9);
   assert.ok(Math.abs(Math.max(...l.points.map(p=>Math.abs(p.x-l.meanX)))-66/1.1)<1e-8);
   assert.ok(Math.abs((l.bandEnd-l.bandStart)/132-stats.sigma/(1.1*d))<1e-9);
   assert.ok(l.points.every(p=>p.x>=24&&p.x<=156));
 }
});
test('zoom preserves outliers, zero variance fallback and physical humidity limits',()=>{
 const p=values=>values.map((value,i)=>({value,id:String(i),label:'R'+i,names:['Room '+i]}));
 const s=distributionStats(p([20,20,20,20,20,20,20,20,20,30]));
 const l=distributionLayout(s,'temperature');
 assert.ok(l.high>30&&l.low<20);
 assert.ok(l.high-l.low>4*s.sigma);
 const singleton=distributionLayout(distributionStats(p([14.2])),'temperature');
 assert.ok(Math.abs(singleton.high-singleton.low-.2)<1e-9);
 assert.equal(singleton.bandStart,singleton.bandEnd);
 for(const values of [[0,0,.1],[99.9,100,100],[0],[100]]){
  const h=distributionLayout(distributionStats(p(values)),'humidity');
  assert.ok(h.low>=0&&h.high<=100&&h.high>h.low);
  assert.ok(h.points.every(p=>p.x>=24-1e-9&&p.x<=156+1e-9));
 }
 const html=distributionMarkup(distributionStats(p([14.199,14.2,14.201])),'temperature');
 assert.match(html,/14,20/);
});
