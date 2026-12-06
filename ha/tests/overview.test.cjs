const {test}=require('node:test');
const assert=require('node:assert/strict'),fs=require('node:fs'),vm=require('node:vm'),path=require('node:path');
const bundle=fs.readFileSync(path.resolve(__dirname,'../../dist/ha/www/smarthome-climate.js'),'utf8');
const sandbox={HTMLElement:class {},customElements:{get:()=>undefined,define(){}},window:{}};
vm.createContext(sandbox);
vm.runInContext(bundle,sandbox,{filename:path.resolve(__dirname,'../../dist/ha/www/smarthome-climate.js')});
vm.runInContext('globalThis.api={FLOORS,zoneConfig,overviewAsset,overviewSummary,overviewDelta,overviewSeries,overviewHistoryPath,band,PALETTE,CLIMATE_LABELS};',sandbox);
const {FLOORS,zoneConfig,overviewAsset,overviewSummary,overviewDelta,overviewSeries,overviewHistoryPath,band,PALETTE,CLIMATE_LABELS}=sandbox.api;
const root=path.resolve(__dirname,'../..');
const siteDir=process.env.SMARTHOME_SITE_DIR||(fs.existsSync(path.join(root,'site'))?path.join(root,'site'):path.join(root,'examples/site'));
const asset=JSON.parse(fs.readFileSync(path.join(siteDir,'overview/house.json'),'utf8'));
const [a,b,c]=FLOORS.ground.zones,[d,e]=FLOORS.first.zones;
const x='climate.test_a',y='climate.test_b',z='climate.test_c';
const start=Date.parse('2026-11-15T08:00:00Z'),end=start+86400000;
const row=(entity_id,value,t=start,state='heat')=>({entity_id,state,last_updated:new Date(t).toISOString(),attributes:{current_temperature:value}});
const selections=zoneConfig({zones:{[a.id]:{source:'live',entity:x},[b.id]:{source:'live',entity:x},[c.id]:{source:'live',entity:y},[d.id]:{source:'live',entity:z},[e.id]:{source:'demo'}}});
test('deduplicate live sources, exclude demo and unavailable readings',()=>{
 const hass={states:{[x]:row(x,20),[y]:row(y,24),[z]:row(z,26)}};
 assert.equal(overviewSummary('ground',selections,hass).avg,22);
 assert.equal(overviewSummary('ground',selections,hass).count,2);
 assert.equal(overviewSummary('first',selections,hass).avg,26);
 assert.equal(overviewDelta(overviewSummary('ground',selections,hass),overviewSummary('first',selections,hass)),4);
 hass.states[z]=row(z,26,start,'unavailable');
 assert.equal(overviewSummary('first',selections,hass).avg,null);
 assert.equal(overviewDelta(overviewSummary('ground',selections,hass),overviewSummary('first',selections,hass)),null);
});
test('demo and live delta is not comparable; pending remains empty',()=>{
 const s=zoneConfig({zones:{[a.id]:{source:'demo'},[d.id]:{source:'live',entity:z}}});
 const h={states:{[z]:row(z,26)}};
 assert.equal(overviewSummary('ground',s,h).source,'demo');
 assert.equal(overviewDelta(overviewSummary('ground',s,h),overviewSummary('first',s,h)),null);
 assert.equal(overviewSummary('ground',zoneConfig({zones:{}}),h).avg,null);
});
test('history averages unique sources at events and preserves gaps',()=>{
 const result=overviewSeries([[row(x,20),row(x,20,start+3600000,'unavailable')],[row(y,24)],[row(z,26,start+7200000)]],selections,start,end,'°C');
 assert.equal(result.ground[0].actual,22);
 assert.equal(result.ground[1].actual,24);
 assert.equal(result.first[0].actual,null);
 assert.equal(result.first.find(p=>p.t===start+7200000).actual,26);
 assert.equal(result.first.at(-1).actual,26);
});
test('validate artwork and history request',()=>{
 assert.equal(overviewAsset(asset),asset);
 assert.throws(()=>overviewAsset({...asset,image:'https://example.com/a.jpg'}));
 assert.throws(()=>overviewAsset({...asset,paths:{ground:'<script>',first:asset.paths.first}}));
 assert.equal(overviewAsset(undefined),null);
 assert.equal(overviewHistoryPath([x,y],start,end).includes('filter_entity_id='+encodeURIComponent(x+','+y)),true);
 assert.equal(overviewHistoryPath([x,y],start,end).includes('significant_changes_only=0'),true);
});

test('thermal palette covers winter, comfort and summer boundaries without gaps',()=>{
 const cases=[[-10,0],[7.99,0],[8,1],[14.99,1],[15,2],[19.99,2],[20,3],[21.99,3],[22,4],[23.99,4],[24,5],[27.99,5],[28,6],[31.99,6],[32,7],[40,7],[null,8],[undefined,8],[NaN,8],[Infinity,8]];
 for(const [value,index] of cases)assert.equal(band(value),index,String(value));
 assert.equal(PALETTE.length,9);assert.equal(CLIMATE_LABELS.length,9);
 assert.equal(new Set(PALETTE.map(p=>p[2])).size,9);
 assert.notEqual(PALETTE[3][2],PALETTE[4][2]);
 assert.notEqual(PALETTE[6][2],PALETTE[7][2]);
});
test('overview badges use larger readable type and all mask colors follow the shared palette',()=>{
 assert.match(bundle,/'font-size':56,'font-weight':700/);
 assert.match(bundle,/const w=k==='first'\?400:560/);
 assert.match(bundle,/y:-47,width:w,height:94/);
 assert.match(bundle,/area\.setAttribute\('fill',mask\)/);
});

test('approved artwork aspect ratio, masks and unheated structure',()=>{
 assert.equal(asset.height,1152);
 // JPEG SOF: verify the actual image is not stretched by the new SVG canvas.
 const bytes=Buffer.from(asset.image.split(',')[1],'base64');
 let dims=null;
 for(let i=2;i+8<bytes.length;){
   assert.equal(bytes[i],255,'JPEG marker');
   const marker=bytes[i+1],len=bytes.readUInt16BE(i+2);
   if([0xc0,0xc1,0xc2].includes(marker)){dims=[bytes.readUInt16BE(i+7),bytes.readUInt16BE(i+5)];break;}
   i+=2+len;
 }
 assert.deepEqual(dims,[1536,1152]);
 assert.throws(()=>overviewAsset({...asset,height:0}));
 const old={...asset};delete old.height;assert.equal(overviewAsset(old),old);
 assert.match(bundle,/const height=this\.overview\.height\?\?1024/);
});
