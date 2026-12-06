const {test}=require('node:test');
const assert=require('node:assert/strict'),fs=require('node:fs'),vm=require('node:vm'),path=require('node:path');
const filename=path.resolve(__dirname,'../../dist/ha/www/smarthome-climate.js');
function node(tag){
 const out={tag,children:[],attrs:{},style:{},events:{},textContent:'',
  append(...items){this.children.push(...items)},replaceChildren(...items){this.children=items},
  setAttribute(k,v){this.attrs[k]=String(v)},addEventListener(k,v){this.events[k]=v},
  getBoundingClientRect(){return {left:0,width:560}},get firstChild(){return this.children[0]}};
 return out;
}
const sandbox={HTMLElement:class {},customElements:{get:()=>undefined,define(){}},window:{},
 document:{createElement:node,createElementNS:(_,tag)=>node(tag)}};
vm.createContext(sandbox);
vm.runInContext(fs.readFileSync(filename,'utf8'),sandbox,{filename});
vm.runInContext('globalThis.api={renderOverviewTrend,renderHistory,SmartHomeClimateCard,FLOORS,zoneConfig};',sandbox);
const {renderOverviewTrend,renderHistory,SmartHomeClimateCard,FLOORS,zoneConfig}=sandbox.api;
const start=Date.parse('2026-01-01T00:00:00Z'),end=start+3600000;
test('overview trend handles missing samples and plots each available floor',()=>{
 const host=node('div');
 renderOverviewTrend(host,null);assert.equal(host.children.length,0);
 renderOverviewTrend(host,{start,end,series:{ground:[{t:start,actual:null}]}});assert.equal(host.children.length,0);
 renderOverviewTrend(host,{start,end,series:{ground:[{t:start,actual:0},{t:end,actual:2}],first:[{t:start,actual:22},{t:end,actual:null}]}});
 const svg=host.firstChild;
 assert.equal(svg.attrs.role,'img');
 assert.equal(svg.children.filter(n=>n.tag==='circle').length,1);
 assert.equal(svg.children.filter(n=>n.tag==='path'&&n.attrs['stroke-width']==='2.5').length,2);
});
test('history chart draws temperatures and state tracks, supports pointer and keyboard cursor',()=>{
 const host=node('div'),cursor=node('div');
 renderHistory(host,cursor,{start,end,points:[]});assert.equal(host.children.length,0);
 renderHistory(host,cursor,{start,end,points:[
  {t:start,actual:0,target:22,valve:'off',action:'idle'},
  {t:start+1800000,actual:1,target:22,valve:'on',action:'heating'},
  {t:end,actual:2,target:22,valve:null,action:null}
 ]});
 const svg=host.firstChild,marker=svg.children.at(-1);
 assert.equal(svg.attrs.tabindex,'0');
 assert.equal(svg.children.filter(n=>n.tag==='rect'&&n.children[0]?.textContent==='off')[0].attrs.fill,'none');
 svg.events.pointerdown({clientX:48});
 assert.match(cursor.textContent,/Stvarna 0,0°.*Ventil off/);
 assert.equal(marker.attrs.visibility,'visible');
 svg.events.pointermove({clientX:548,pointerType:'mouse'});assert.match(cursor.textContent,/Stvarna 2,0°/);
 svg.events.keydown({key:'ArrowLeft',preventDefault(){}});assert.match(cursor.textContent,/Ventil on/);
 renderHistory(host,cursor,{start,end,points:[{t:start,actual:null,target:null,valve:null,action:null}]});
 assert.ok(host.firstChild.children.some(n=>n.textContent==='Nema zabilježene temperature'));
});
function cardFixture(){
 const card=Object.create(SmartHomeClimateCard.prototype),nodes=new Map();
 const get=k=>{if(!nodes.has(k))nodes.set(k,node(k));return nodes.get(k)};
 card.shadowRoot={querySelector:get,getElementById:id=>get('#'+id),querySelectorAll:()=>[]};
 card.registry=false;card.floors=FLOORS;card.floorKeys=Object.keys(FLOORS);card.floor='ground';
 card.historyRequest=0;card.overviewAt=0;card.overviewLoading=false;
 const zone=FLOORS.ground.zones[0],entity='climate.test_room';
 card.selections=zoneConfig({zones:{[zone.id]:{source:'live',entity}}});
 card._hass={states:{[entity]:{state:'heat',attributes:{current_temperature:0}}}};
 return {card,get,entity};
}
test('overview map shows a real zero reading, missing floor, and navigable masks',()=>{
 const {card,get}=cardFixture(),site=process.env.SMARTHOME_SITE_DIR||'examples/site';
 card.overview=JSON.parse(fs.readFileSync(path.resolve(site,'overview/house.json'),'utf8'));
 card.showFloor('overview');
 assert.equal(get('#overview-ground').textContent,'0,0°');
 assert.equal(get('#overview-first').textContent,'—');
 assert.equal(card.overviewEls.get('ground').area.attrs['fill-opacity'],'0.34');
 assert.equal(card.overviewEls.get('first').area.attrs['fill-opacity'],'0');
 assert.equal(get('#overview-delta').textContent,'—');
 assert.match(get('#overview-message').textContent,/HA vezu/);
 let selected;card.showFloor=k=>selected=k;
 card.overviewEls.get('first').area.onkeydown({key:'Enter',preventDefault(){}});
 assert.equal(selected,'first');
 card.overviewEls.get('ground').area.onclick();assert.equal(selected,'ground');
});
test('overview history loads, caches, and retains last good result on failure',async()=>{
 const {card,get,entity}=cardFixture();card.floor='overview';
 let calls=0;
 card._hass.callApi=async(method,url)=>{
  calls++;assert.equal(method,'GET');assert.ok(url.includes(entity));
  return [[{entity_id:entity,state:'heat',last_updated:new Date(Date.now()-60000).toISOString(),attributes:{current_temperature:21}}]];
 };
 card.refreshOverviewHistory();assert.equal(card.overviewLoading,true);
 await new Promise(setImmediate);
 assert.equal(card.overviewLoading,false);assert.equal(calls,1);
 assert.match(get('#overview-message').textContent,/LIVE/);
 assert.ok(get('#overview-plot').firstChild);
 card.refreshOverviewHistory();assert.equal(calls,1);
 const previous=card.overviewData;card.overviewAt=0;
 card._hass.callApi=async()=>{throw Error('network')};
 card.refreshOverviewHistory();await new Promise(setImmediate);
 assert.equal(card.overviewData,previous);
 assert.match(get('#overview-message').textContent,/Povijest nije dostupna/);
});
