const {test}=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs'),vm=require('node:vm'),path=require('node:path');
const bundle=fs.readFileSync(path.resolve(__dirname,'../../dist/ha/www/smarthome-climate.js'),'utf8');
const sandbox={HTMLElement:class {},customElements:{get:()=>undefined,define(){}},window:{}};
vm.createContext(sandbox);
vm.runInContext(bundle,sandbox,{filename:path.resolve(__dirname,'../../dist/ha/www/smarthome-climate.js')});
vm.runInContext('globalThis.api={historyConfig,valveSource,historyPath,historyData,currentValve,pointAt,stepPath,timelineSegments,SmartHomeClimateCard};',sandbox);
const {historyConfig,valveSource,historyPath,historyData,currentValve,pointAt,stepPath,timelineSegments,SmartHomeClimateCard}=sandbox.api;
const entity='climate.test_thermostat',valve='switch.test_valve', start=Date.parse('2026-11-15T08:00:00Z'),end=start+3600000;
const iso=t=>new Date(t).toISOString();
const c=(offset,temp,attrs={},state='heat')=>({entity_id:entity,state,last_changed:iso(start-10000),last_updated:iso(start+offset),attributes:{current_temperature:temp,temperature:22,hvac_action:'idle',...attrs}});
const v=(offset,state)=>({entity_id:valve,state,last_updated:iso(start+offset),attributes:{}});
const plain=x=>JSON.parse(JSON.stringify(x));
test('history API requests complete attributes and updates from selected entity only',()=>{
 const p=new URL(historyPath(entity,{entity:valve},start,end),'https://ha.example/api/');
 assert.equal(p.pathname,'/api/history/period/'+encodeURIComponent(iso(start)));
 assert.equal(p.searchParams.get('filter_entity_id'),entity+','+valve);
 assert.equal(p.searchParams.get('end_time'),iso(end));
 assert.equal(p.searchParams.get('significant_changes_only'),'0');
 assert.equal(p.searchParams.has('no_attributes'),false);
 assert.equal(p.searchParams.has('minimal_response'),false);
});
test('attribute-only changes use last_updated; independent target and output values',()=>{
 const d=historyData([[c(-1000,20,{output_valve_status:'off'}),c(1000,20.5,{temperature:23,hvac_action:'heating',output_valve_status:'on'})]],entity,null,start,end,'°C');
 assert.deepEqual(plain(d.points),[{t:start,actual:20,target:22,action:'idle',valve:'off'},{t:start+1000,actual:20.5,target:23,action:'heating',valve:'on'},{t:end,actual:20.5,target:23,action:'heating',valve:'on'}]);
 assert.equal(d.valveKnown,true);
});
test('HVAC demand never fabricates valve feedback; exact and configurable attributes only',()=>{
 const d=historyData([[c(10,20,{hvac_action:'heating',valve_position:100})]],entity,null,start,end,'°C');
 assert.equal(d.valveKnown,false); assert.equal(d.points[0].valve,null);
 assert.equal(currentValve({[entity]:c(0,20,{'Output Valve Status':false})},entity,null),'off');
 assert.equal(currentValve({[entity]:c(0,20,{my_output:35})},entity,{attribute:'my_output'}),'35');
 assert.equal(currentValve({[valve]:v(0,'on')},entity,{entity:valve}),'on');
});
test('independent relay history joins without interpolating unavailable states',()=>{
 const d=historyData([[c(-100,20),c(500,20.5),c(1000,null,{},'unavailable')],[v(-20,'off'),v(500,'on'),v(1500,'unavailable')]],entity,{entity:valve},start,end,'°C');
 assert.deepEqual(plain(d.points.map(p=>[p.t-start,p.actual,p.valve])),[[0,20,'off'],[500,20.5,'on'],[1000,null,'on'],[1500,null,null],[3600000,null,null]]);
 assert.equal(pointAt(d.points,start+900).actual,20.5);
 assert.equal(pointAt(d.points,start+1500).valve,null);
 assert.deepEqual(plain(timelineSegments(d.points,'valve')),[{start,end:start+500,value:'off'},{start:start+500,end:start+1500,value:'on'}]);
});
test('no fabricated initial sample, Fahrenheit conversion, unknowns break line',()=>{
 const d=historyData([[c(1000,68,{temperature:77}),c(2000,null,{},'unknown'),c(3000,77,{temperature:77})]],entity,null,start,end,'°F');
 assert.equal(pointAt(d.points,start),null);
 assert.equal(d.points[0].actual,20);
 assert.equal(d.points[0].target,25);
 assert.equal(d.points[1].actual,null);
 assert.equal(d.points[2].actual,25);
 assert.equal(stepPath(d.points,'actual',t=>(t-start)/1000,v=>v),'M1.00 20.00H2.00M3.00 25.00H3600.00V25.00');
 assert.equal(historyData([],entity,null,start,end).points.length,0);
});
test('valve override validation rejects unsupported entities and ambiguous maps',()=>{
 assert.equal(historyConfig({valves:{[entity]:{entity:valve}}}).valves[entity].entity,valve);
 for(const spec of [{},{entity:'climate.other'},{entity:valve,attribute:'x'},{attribute:''}]){
  assert.throws(()=>historyConfig({valves:{[entity]:spec}}));
 }
});
test('selection changes invalidate pending request; history only uses read API',()=>{
 const fake={historyRequest:5,historyStarted:true,historyData:{}};
 SmartHomeClimateCard.prototype.invalidateHistory.call(fake);
 assert.equal(fake.historyRequest,6);assert.equal(fake.historyStarted,false);assert.equal(fake.historyData,null);
 assert.match(bundle,/callApi\('GET',historyPath/);
 assert.doesNotMatch(bundle,/callService\s*\(|call_service|hass-more-info/);
});

test('valve bindings are explicit and no cross-room fallback exists',()=>{
 const options=historyConfig({valves:{[entity]:{entity:valve}}});
 assert.equal(valveSource(options,entity).entity,valve);
 assert.equal(valveSource(options,'climate.other'),null);
});
test('compact time dropdown reanchors to now; no previous/next buttons',()=>{
 const fake={historyHours:24,historyEnd:start,loads:0,loadHistory(){this.loads++}};
 SmartHomeClimateCard.prototype.changeHistory.call(fake,6);
 assert.equal(fake.historyHours,6);assert.equal(fake.historyEnd,null);assert.equal(fake.loads,1);
 SmartHomeClimateCard.prototype.changeHistory.call(fake,5);assert.equal(fake.loads,1);
 assert.match(bundle,/id="history-hours"/);assert.match(bundle,/id="history-now"/);
 assert.doesNotMatch(bundle,/id="history-back"|id="history-forward"/);
});
