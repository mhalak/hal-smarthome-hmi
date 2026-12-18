const PALETTE = __CLIMATE_PALETTE__;
const CLIMATE_LIMITS = __CLIMATE_LIMITS__;
const CLIMATE_LABELS = __CLIMATE_LABELS__;
const band = v => !Number.isFinite(v) ? PALETTE.length-1 : CLIMATE_LIMITS.findIndex(limit=>limit===null||v<limit);
const fmt = v => v === null ? '—' : v.toFixed(1).replace('.', ',')+'°';
const SOURCE_LABEL = {live:'LIVE',demo:'DEMO',pending:'NEDODIJELJENO',unavailable:'NEDOSTUPNO'};
const ZONE_IDS = new Set(Object.values(FLOORS).flatMap(f => f.zones.map(z => z.id)));
const own = (obj,key) => Object.prototype.hasOwnProperty.call(obj,key);
const mapping = x => x !== null && typeof x === 'object' && !Array.isArray(x);
const entityId = x => typeof x === 'string' && /^(climate|sensor)\.[a-z0-9_]+$/.test(x);
// V2 is a runtime HA layout: the registry supplies stable floor/area IDs, never generated site SVGs.
const registryId = x => typeof x==='string' && /^[a-zA-Z0-9_-]{1,128}$/.test(x);
function registryMode(config){
  if(!mapping(config))throw Error('Invalid card configuration');
  if(own(config,'layout_version')){
    if(config.layout_version!==2)throw Error('Unsupported layout version');
    return true;
  }
  return !['zones','entities','demo','overview','default_floor','humidity_entities','history'].some(k=>own(config,k));
}
function discoverLayout(hass){
  const floors=Object.create(null), entries=Object.values(hass?.floors||{}).filter(f=>registryId(f?.floor_id)&&typeof f.name==='string'&&f.name.trim());
  const metric=f=>Number.isFinite(f.order)?f.order:Number.isFinite(f.level)?f.level:0;
  entries.sort((a,b)=>metric(a)-metric(b)||a.floor_id.localeCompare(b.floor_id));
  for(const f of entries)floors['ha:'+f.floor_id]={label:f.name,svg:null,zones:[]};
  for(const a of Object.values(hass?.areas||{})){
    if(!registryId(a?.area_id)||typeof a.name!=='string'||!a.name.trim()||!registryId(a.floor_id))continue;
    const floor=floors['ha:'+a.floor_id];
    if(floor&&!floor.zones.some(z=>z.id===a.area_id))floor.zones.push({id:a.area_id,name:a.name});
  }
  for(const f of Object.values(floors))f.zones.sort((a,b)=>a.name.localeCompare(b.name)||a.id.localeCompare(b.id));
  return floors;
}
function registrySelections(config){
  if(own(config,'entities')||config.demo===true)throw Error('Registry layout requires explicitly bound live zones');
  if(own(config,'zones')&&!mapping(config.zones))throw Error('zones must be a mapping');
  const zones=config.zones||{};
  for(const [id,spec] of Object.entries(zones)){
    if(!registryId(id)||spec?.source==='demo')throw Error('Invalid registry zone: '+id);
  }
  return zoneConfig({zones},new Set(Object.keys(zones)));
}
function zoneConfig(config,zoneIds=ZONE_IDS) {
  if (!mapping(config)) throw Error('Invalid card configuration');
  const result = Object.create(null);
  if (own(config,'zones')) {
    if (!mapping(config.zones) || own(config,'entities')) throw Error('Use zones or legacy entities, not both');
    for (const [id, spec] of Object.entries(config.zones)) {
      if (!zoneIds.has(id) || !mapping(spec) || !['live','demo','pending'].includes(spec.source)) throw Error('Invalid zone: '+id);
      if (spec.source === 'live' ? !entityId(spec.entity) : own(spec,'entity')) throw Error('Invalid entity for zone: '+id);
      result[id] = {source:spec.source, ...(spec.source==='live'?{entity:spec.entity}:{})};
    }
    // Explicit zones mode never inherits global demo. Unspecified is always pending.
  } else {
    if (own(config,'entities') && !mapping(config.entities)) throw Error('entities must be a mapping');
    for (const [id, entity] of Object.entries(config.entities || {})) {
      if (!zoneIds.has(id) || !entityId(entity)) throw Error('Invalid legacy entity for zone: '+id);
    }
    for (const id of zoneIds) {
      result[id] = config.demo === true ? {source:'demo'} : own(config.entities || {},id) ? {source:'live',entity:config.entities[id]} : {source:'pending'};
    }
  }
  return result;
}
function degrees(raw, unit) {
  if ((typeof raw !== 'number' && typeof raw !== 'string') || String(raw).trim() === '') return null;
  let value = Number(raw);
  if (!Number.isFinite(value)) return null;
  if (unit === '°F' || unit === 'F') value = (value - 32)*5/9;
  else if (unit && !['°C','C'].includes(unit)) return null;
  return value;
}
function reading(zone, selections, hass) {
  const spec = selections[zone.id] || {source:'pending'};
  const empty = {value:null,target:null,entity:null,mode:null,action:null};
  if (spec.source === 'demo') return {...empty,status:'demo',value:zone.demo};
  if (spec.source === 'pending') return {...empty,status:'pending'};
  const state = hass?.states?.[spec.entity], climate = spec.entity.startsWith('climate.');
  if (!state || state.state == null || ['unknown','unavailable'].includes(state.state)) return {...empty,status:'unavailable',entity:spec.entity};
  const a = state.attributes || {};
  const unit = climate ? (a.temperature_unit || a.unit_of_measurement || hass?.config?.unit_system?.temperature) : a.unit_of_measurement;
  const value = degrees(climate ? a.current_temperature : state.state,unit);
  return {status:value===null?'unavailable':'live',value,entity:spec.entity,
    target:climate?degrees(a.temperature,unit):null,
    mode:climate?String(state.state):null,
    action:climate&&typeof a.hvac_action==='string'?a.hvac_action:null};
}
function humidityConfig(config,zoneIds=ZONE_IDS){
  const result=Object.create(null);
  if(config===undefined)return result;
  if(!mapping(config))throw Error('humidity_entities must be a mapping');
  for(const [id,entity] of Object.entries(config)){
    if(!zoneIds.has(id)||typeof entity!=='string'||!/^sensor\.[a-z0-9_]+$/.test(entity))throw Error('Invalid humidity source for '+id);
    result[id]=entity;
  }
  return result;
}
function humidityPercent(raw){
  if((typeof raw!=='number'&&typeof raw!=='string')||String(raw).trim()==='')return null;
  const v=Number(raw);return Number.isFinite(v)&&v>=0&&v<=100?v:null;
}
function humidityReading(zone,r,selections,humidity,hass){
  if(selections[zone.id]?.source!=='live')return null;
  const source=humidity[zone.id];
  if(source){
    const state=hass?.states?.[source];
    if(!available(state)||state.attributes?.unit_of_measurement!=='%')return null;
    return humidityPercent(state.state);
  }
  // Direct thermostat humidity only; a shared source is not proof of a second room's humidity measurement.
  if(Object.values(selections).filter(spec=>spec.source==='live'&&spec.entity===r.entity).length!==1)return null;
  const state=hass?.states?.[r.entity];
  if(!available(state))return null;
  const a=state.attributes;
  return humidityPercent(a?.current_humidity)??humidityPercent(a?.humidity);
}
function roomHumidity(zone,r,selections,humidity,hass){return r.status==='live'?humidityReading(zone,r,selections,humidity,hass):null;}
const humidityText=v=>v===null?'':Math.round(v)+'%';
function svgNode(tag,attrs){
  const node=document.createElementNS('http://www.w3.org/2000/svg',tag);
  for(const [k,v] of Object.entries(attrs))node.setAttribute(k,String(v));
  return node;
}
function measurementIcon(kind,x,y,size){
  const g=svgNode('g',{transform:'translate('+x+' '+y+') scale('+size/24+')',fill:'none',stroke:'currentColor','stroke-width':2.2,'stroke-linecap':'round','stroke-linejoin':'round','pointer-events':'none','aria-hidden':'true'});
  const path=kind==='temperature'?'M9 15.4V5a3 3 0 0 1 6 0v10.4a5 5 0 1 1-6 0 M12 9v8 M12 20v.1':'M12 2 C9 7 5 11 5 15a7 7 0 0 0 14 0c0-4-4-8-7-13 Z';
  g.append(svgNode('path',{d:path}));return g;
}
function mapMeasurements(temp){
  const x=Number(temp.getAttribute('x')),y=Number(temp.getAttribute('y'));
  const icon=measurementIcon('temperature',x-52,y-26,23),drop=measurementIcon('humidity',x-40,y+8,19);
  temp.setAttribute('x',x+12);temp.setAttribute('font-size',30);
  const humidity=svgNode('text',{x:x+10,y:y+29,'text-anchor':'middle','font-size':23,'font-weight':600,fill:'#A4B3C1','pointer-events':'none',class:'room-humidity'});
  drop.setAttribute('color','@color:house@');drop.setAttribute('display','none');
  humidity.setAttribute('display','none');temp.after(icon,drop,humidity);
  return {icon,drop,humidity};
}
function setMapMeasurements(els,r,h,color){
  const show=r.status==='live'||r.status==='demo';
  els.icon.setAttribute('display',show?'inline':'none');els.icon.setAttribute('color',color);
  const visible=show&&h!==null;
  els.drop.setAttribute('display',visible?'inline':'none');
  els.humidity.setAttribute('display',visible?'inline':'none');
  els.humidity.textContent=visible?humidityText(h):'';
}

// Short chart names keep two cards readable. Full original room name is retained in tooltips.
const CHART_NAMES=__CHART_NAMES__;
function distributionStats(points){
  const count=points.length;
  if(!count)return {count,avg:null,sigma:null,points};
  const avg=points.reduce((sum,p)=>sum+p.value,0)/count;
  const sigma=Math.sqrt(points.reduce((sum,p)=>sum+(p.value-avg)**2,0)/count);
  return {count,avg,sigma,points};
}
function floorDistributions(zones,readings,selections,humidity,hass){
  const groups={live:{temperature:new Map(),humidity:new Map()},demo:{temperature:new Map(),humidity:new Map()}};
  const add=(target,id,value,zone)=>{
    if(!Number.isFinite(value))return;
    const existing=target.get(id);
    if(existing){if(!existing.names.includes(zone.name))existing.names.push(zone.name);return;}
    target.set(id,{id,value,label:own(CHART_NAMES,zone.id)?CHART_NAMES[zone.id]:zone.name,names:[zone.name]});
  };
  for(const [i,zone] of zones.entries()){
    const r=readings[i];
    if(r.status==='demo')add(groups.demo.temperature,zone.id,r.value,zone);
    if(r.status==='live')add(groups.live.temperature,r.entity,r.value,zone);
    if(selections[zone.id]?.source==='live'){
      // A companion humidity sensor can remain available even if temperature is unavailable.
      const h=humidityReading(zone,r,selections,humidity,hass);
      const id=humidity[zone.id]||r.entity;
      if(id)add(groups.live.humidity,id,h,zone);
    }
  }
  return Object.fromEntries(Object.entries(groups).map(([k,g])=>[k,Object.fromEntries(Object.entries(g).map(([kind,points])=>[kind,distributionStats([...points.values()])]))]));
}
function distributionLayout(stats,kind){
  if(!stats.count)return null;
  const avg=stats.avg,humidity=kind==='humidity';
  const maxDeviation=Math.max(0,...stats.points.map(p=>Math.abs(p.value-avg)));
  // Symmetric axis: the most distant observation is at 1/1.1 of the half-span.
  // Keep sigma independent of the chosen scale. Use a fallback only for numerical zero.
  const half=maxDeviation>1e-9?maxDeviation*1.1:humidity?.5:.1;
  const low=humidity?Math.max(0,avg-half):avg-half,high=humidity?Math.min(100,avg+half):avg+half;
  const x=v=>24+(v-low)/(high-low)*132,clamp=(v,lo,hi)=>Math.max(lo,Math.min(hi,v));
  const lanes=[];
  const points=[...stats.points].sort((a,b)=>a.value-b.value||a.id.localeCompare(b.id)).map(p=>{
    const px=x(p.value),w=Math.min(164,Math.max(15,Array.from(p.label).length*6.5+4));
    const labelX=clamp(px,4+w/2,176-w/2);
    const interval=[labelX-w/2-2,labelX+w/2+2];
    let lane=lanes.findIndex(items=>items.every(other=>interval[1]<=other[0]||interval[0]>=other[1]));
    if(lane<0){lane=lanes.length;lanes.push([]);}
    lanes[lane].push(interval);
    return {...p,x:px,labelX,lane,interval,y:41+lane*25};
  });
  const axis=41+Math.max(2,lanes.length)*25-10;
  const ticks=[low,avg,high].filter((v,i,a)=>i===0||Math.abs(v-a[i-1])>1e-9);
  return {low,high,meanX:x(avg),bandStart:x(clamp(avg-stats.sigma,low,high)),bandEnd:x(clamp(avg+stats.sigma,low,high)),points,axis,height:axis+19,ticks:ticks.map(v=>({value:v,x:x(v)}))};
}
const chartEscape=v=>String(v).replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
function chartNumber(v,places){return v.toFixed(places).replace('.',',');}
function distributionMarkup(stats,kind){
  const humidity=kind==='humidity',unit=humidity?'%':'°',name=humidity?'Vlažnost':'Temperatura';
  const color=humidity?'@color:house@':PALETTE[band(stats.avg)][1];
  const icon=humidity?'M12 2C9 7 5 11 5 15a7 7 0 0 0 14 0c0-4-4-8-7-13Z':'M9 15.4V5a3 3 0 0 1 6 0v10.4a5 5 0 1 1-6 0 M12 9v8';
  const avg=stats.count?chartNumber(stats.avg,humidity&&Number.isInteger(Math.round(stats.avg*10)/10)?0:1)+unit:'—';
  const dev=stats.count?'±'+chartNumber(stats.sigma,2)+unit:'—';
  const head='<div class="distribution-head"><div class="distribution-name"><svg viewBox="0 0 24 24" aria-hidden="true" style="color:'+color+'"><path d="'+icon+'"/></svg><span>'+name+'</span></div><div class="distribution-values"><strong style="color:'+color+'">'+avg+'</strong><span title="Populacijska standardna devijacija'+(humidity?' (postotni bodovi)':'')+'">'+dev+'</span></div></div>';
  const layout=distributionLayout(stats,kind);
  if(!layout)return head+'<div class="distribution-empty">Nema mjerenja</div>';
  const l=layout,px=v=>v.toFixed(3),d=stats.sigma>0.000000001;
  const base='<svg class="distribution-plot" viewBox="0 0 180 '+l.height+'" role="img" aria-label="'+name+', '+stats.count+' izvora, prosjek '+avg+', standardna devijacija '+dev+'">';
  let chart=base;
  if(d)chart+='<rect x="'+px(l.bandStart)+'" y="17" width="'+px(l.bandEnd-l.bandStart)+'" height="'+(l.axis-17)+'" rx="3" fill="'+color+'" opacity=".18"/>';
  chart+='<line x1="'+px(l.meanX)+'" y1="12" x2="'+px(l.meanX)+'" y2="'+(l.axis+3)+'" stroke="#D8E2EA" stroke-dasharray="3 3"/>';
  // When sigma is zero or too narrow, use one centered marker rather than overlapping text.
  if(l.bandEnd-l.bandStart>=24){
    for(const [x,label] of [[l.bandStart,'−σ'],[l.bandEnd,'+σ']])chart+='<text x="'+px(x)+'" y="10" class="distribution-axis-label">'+label+'</text>';
  }else chart+='<text x="'+px(l.meanX)+'" y="10" class="distribution-axis-label">'+(d?'±σ':'σ = 0')+'</text>';
  for(const p of l.points){
    const tooltip=p.names.join(' / ')+': '+chartNumber(p.value,Math.abs(p.value-Math.round(p.value))<1e-8&&humidity?0:2)+unit+' ('+p.id+')';
    chart+='<g><title>'+chartEscape(tooltip)+'</title><text x="'+px(p.labelX)+'" y="'+(p.y-9)+'" class="distribution-room-label">'+chartEscape(p.label)+'</text><circle cx="'+px(p.x)+'" cy="'+p.y+'" r="4.5" fill="'+color+'" stroke="@color:background@" stroke-width="1.3"/></g>';
  }
  chart+='<line x1="24" x2="156" y1="'+l.axis+'" y2="'+l.axis+'" stroke="@color:border@" stroke-width="1.5"/>';
  // A mean close to the physical humidity boundary may not have room for three axis labels.
  // Narrow distributions require extra tick precision so distinct positions don't share a rounded label.
  let tickPlaces=Math.max(1,Math.min(10,Math.ceil(-Math.log10((l.high-l.low)/2))+1));
  while(tickPlaces<10&&new Set(l.ticks.map(t=>chartNumber(t.value,tickPlaces))).size<l.ticks.length)tickPlaces++;
  const accepted=[];const ticks=[...l.ticks].sort((a,b)=>Math.abs(a.value-stats.avg)-Math.abs(b.value-stats.avg));
  for(const t of ticks){
    if(accepted.some(other=>Math.abs(other-t.x)<34))continue;accepted.push(t.x);
    chart+='<line x1="'+px(t.x)+'" x2="'+px(t.x)+'" y1="'+(l.axis-3)+'" y2="'+(l.axis+3)+'" stroke="@color:border@"/><text x="'+px(t.x)+'" y="'+(l.axis+15)+'" class="distribution-axis-label">'+chartNumber(t.value,humidity&&Number.isInteger(t.value)?0:tickPlaces)+unit+'</text>';
  }
  return head+chart+'</svg>';
}

function statistics(readings) {
  const live = new Map(), demo = [];
  for (const r of readings) {
    if (r.status==='live' && r.value!==null) live.set(r.entity,r.value);
    else if (r.status==='demo' && r.value!==null) demo.push(r.value);
  }
  const summarize=values=>({count:values.length,avg:values.length?values.reduce((a,b)=>a+b,0)/values.length:null,min:values.length?Math.min(...values):null,max:values.length?Math.max(...values):null});
  return {live:summarize([...live.values()]),demo:summarize(demo)};
}
function statusStyle(r) {
  if (r.status==='pending') return ['@color:header@','#A4B3C1'];
  if (r.status==='unavailable') return ['@color:header@','#FCA5A5'];
  return PALETTE[band(r.value)].slice(0,2);
}
function zonePresentation(r) {
  const mapped=r.status!=='pending';
  return {mapped, temperatureText:!mapped?'':r.status==='unavailable'?'!':fmt(r.value),
    colors:statusStyle(r)};
}
const MODE_LABEL={heat:'Grijanje',cool:'Hlađenje',off:'Isključen',auto:'Auto',heat_cool:'Grijanje / hlađenje',dry:'Odvlaživanje',fan_only:'Ventilacija'};
const ACTION_LABEL={heating:'Grije',cooling:'Hladi',idle:'Mirovanje',off:'Isključeno',drying:'Odvlažuje',fan:'Ventilira',preheating:'Predgrijavanje',defrosting:'Odmrzavanje'};
const labelFor=(labels,v)=>v===null?'—':(own(labels,v)?labels[v]:v);
// House overview, using existing source bindings and recorder history.
const OVERVIEW_KEYS=['ground','first'], OVERVIEW_SPAN=86400000;
function overviewAsset(o){
  if(o===undefined)return null;
  if(!mapping(o)||(o.height!==undefined&&o.height!==1024&&o.height!==1152)||typeof o.image!=='string'||!/^data:image\/jpeg;base64,[A-Za-z0-9+/]+={0,2}$/.test(o.image)||!OVERVIEW_KEYS.every(k=>typeof o.paths?.[k]==='string'&&/^[MLZ0-9\s.,-]+$/i.test(o.paths[k])))throw Error('Invalid house artwork');
  return o;
}
function overviewIds(key,selections,floors=FLOORS){
  return [...new Set(floors[key].zones.map(z=>selections[z.id]).filter(s=>s?.source==='live').map(s=>s.entity))];
}
function overviewSummary(key,selections,hass,floors=FLOORS){
  const zones=floors[key].zones,stats=statistics(zones.map(z=>reading(z,selections,hass)));
  const live=overviewIds(key,selections,floors),demo=zones.filter(z=>selections[z.id]?.source==='demo');
  const source=live.length?'live':demo.length?'demo':'pending';
  const chosen=source==='pending'?{avg:null,count:0}:stats[source];
  return {source,avg:chosen.avg,count:chosen.count,total:source==='live'?live.length:demo.length};
}
function overviewDelta(a,b){
  return a.source===b.source&&a.source!=='pending'&&a.avg!==null&&b.avg!==null?b.avg-a.avg:null;
}
function overviewSeries(response,selections,start,end,unit,floors=FLOORS){
  if(!Array.isArray(response))throw Error('Unexpected history response');
  const keys=Object.keys(floors),ids=[...new Set(keys.flatMap(k=>overviewIds(k,selections,floors)))];
  const histories=new Map(ids.map(id=>[id,historyData(response,id,null,start,end,unit).points]));
  const times=[...new Set([start,end,...[...histories.values()].flatMap(ps=>ps.map(p=>p.t))])].sort((a,b)=>a-b);
  return Object.fromEntries(keys.map(k=>[k,times.map(t=>{
    const values=overviewIds(k,selections,floors).map(id=>pointAt(histories.get(id),t)?.actual).filter(Number.isFinite);
    return {t,actual:values.length?values.reduce((a,b)=>a+b,0)/values.length:null};
  })]));
}
function overviewHistoryPath(ids,start,end){
  return 'history/period/'+encodeURIComponent(new Date(start).toISOString())+'?filter_entity_id='+encodeURIComponent(ids.join(','))+'&end_time='+encodeURIComponent(new Date(end).toISOString())+'&significant_changes_only=0';
}
const TREND_COLORS=['@color:house@','#FB923C','@color:grid@','@color:battery@','@color:solar@'];
const trendColor=i=>TREND_COLORS[i%TREND_COLORS.length];
function renderOverviewTrend(host,data){
  host.replaceChildren();if(!data)return;
  let lo=Infinity,hi=-Infinity;
  for(const k of Object.keys(data.series))for(const p of data.series[k])if(Number.isFinite(p.actual)){lo=Math.min(lo,p.actual);hi=Math.max(hi,p.actual);}
  if(!Number.isFinite(lo))return;
  const min=Math.floor(lo-1),max=Math.max(min+4,Math.ceil(hi+1));
  const x=t=>42+346*(t-data.start)/(data.end-data.start),y=v=>132-116*(v-min)/(max-min);
  const s=svgNode('svg',{viewBox:'0 0 400 160',role:'img','aria-label':'Prosječna temperatura etaža kroz 24 sata'});
  const add=(tag,attrs,text)=>{const n=svgNode(tag,attrs);if(text!==undefined)n.textContent=text;s.append(n);};
  for(let i=0;i<=4;i++){
    const v=min+(max-min)*i/4,yy=y(v);
    add('path',{d:'M42 '+yy+' H388',stroke:'@color:border@',fill:'none'});
    add('text',{x:36,y:yy+4,'text-anchor':'end',fill:'#A4B3C1','font-size':11},Number(v.toFixed(1))+'°');
  }
  for(let i=0;i<=4;i++){
    const t=data.start+(data.end-data.start)*i/4;
    add('text',{x:x(t),y:151,'text-anchor':i===0?'start':i===4?'end':'middle',fill:'#A4B3C1','font-size':11},timeLabel(t));
  }
  for(const [i,k] of Object.keys(data.series).entries()){
    const color=trendColor(i);
    const points=data.series[k];
    add('path',{d:stepPath(points,'actual',x,y),fill:'none',stroke:color,'stroke-width':2.5,'stroke-linejoin':'round'});
    const last=points.at(-1);
    if(last&&Number.isFinite(last.actual))add('circle',{cx:x(last.t),cy:y(last.actual),r:2.5,fill:color});
  }
  host.append(s);
}

// Registry geometry is optional. The raw stored config survives registry changes; only normalized data renders.
function geometryRegistry(floors){
  const result=Object.create(null),keys=Object.keys(floors);
  result.overview=[...keys,...keys.flatMap(k=>floors[k].zones.map(z=>z.id))];
  for(const k of keys)result[k]=floors[k].zones.map(z=>z.id);
  return result;
}
function normalizeRegistryGeometry(raw,floors){
  return globalThis.SmartHomeClimateGeometry.normalizeLayout(raw,geometryRegistry(floors));
}
function geometryPath(mask,width,height){
  const ring=points=>points.map(([x,y],i)=>(i?'L':'M')+String(x*width)+' '+String(y*height)).join(' ')+' Z';
  return (mask.rings||[mask.outer,...(mask.holes||[])]).map(ring).join(' ');
}
function geometryTarget(surface,id,floors,selections,humidity,hass){
  if(surface==='overview'&&own(floors,id)){
    const v=overviewSummary(id,selections,hass,floors);
    return {name:floors[id].label,value:v.avg,status:v.source==='live'&&v.avg===null?'unavailable':v.source,floor:id,zone:null,humidity:null,interactive:true};
  }
  const keys=surface==='overview'?Object.keys(floors):own(floors,surface)?[surface]:[];
  for(const k of keys){
    const zone=floors[k].zones.find(z=>z.id===id);
    if(!zone)continue;
    const r=reading(zone,selections,hass);
    return {name:zone.name,value:r.value,status:r.status,floor:k,zone:id,humidity:roomHumidity(zone,r,selections,humidity,hass),interactive:r.status!=='pending'};
  }
  return null;
}
class SmartHomeClimateCard extends HTMLElement {
  constructor() { super(); this.attachShadow({mode:'open'}); this.floor='ground'; this.mode='map'; this.selected=null; this.historyRequest=0; this.historyHours=24; this.historyEnd=null; }
  setConfig(config) {
    this.registry=registryMode(config);
    this.floors=this.registry?discoverLayout(this._hass):FLOORS;
    this.floorKeys=Object.keys(this.floors);
    this.layoutSignature=JSON.stringify(this.floors);
    this.selections=this.registry?registrySelections(config):zoneConfig(config);
    const humidityIds=this.registry?new Set(Object.keys(this.selections)):ZONE_IDS;
    this.historyOptions=historyConfig(config.history); this.humidityEntities=humidityConfig(config.humidity_entities,humidityIds); this.invalidateHistory(); this.historyHours=24; this.historyEnd=null;
    this.overview=this.registry?null:overviewAsset(config.overview);this.overviewToken={};this.overviewData=null;this.overviewAt=0;this.overviewLoading=false;this.overviewMessage='';
    this.config={...config}; this.refreshRegistryGeometry(); this.floor=this.registry?'overview':config.default_floor==='first'?'first':config.default_floor==='ground'?'ground':this.overview?'overview':'ground'; this.selected=null; this.render();
  }
  set hass(hass) {
    this._hass=hass;
    if(!this.config)return;
    if(this.registry&&hass?.floors&&hass?.areas){
      const floors=discoverLayout(hass),signature=JSON.stringify(floors);
      if(signature!==this.layoutSignature){
        this.layoutSignature=signature;this.floors=floors;this.floorKeys=Object.keys(floors);this.refreshRegistryGeometry();
        if(this.floor!=='overview'&&!own(floors,this.floor))this.floor='overview';
        this.overviewToken={};this.overviewData=null;this.overviewAt=0;this.overviewLoading=false;this.overviewMessage='';
        this.render();return;
      }
    }
    this.update();if(this.selected&&!this.historyStarted)this.loadHistory();
  }
  refreshRegistryGeometry(){
    this.geometry=this.registry?normalizeRegistryGeometry(this.config?.geometry,this.floors):null;
  }
  geometrySurface(key){return this.geometry?.layout.surfaces[key]||null;}
  geometryHasImage(key){return !!this.geometrySurface(key)?.image;}
  geometrySelect(target){
    if(!target?.interactive)return;
    if(this.floor!==target.floor)this.showFloor(target.floor);
    if(target.zone)this.select(target.zone);
  }
  buildGeometry(key){
    const map=this.shadowRoot.querySelector('.map-wrap'),surface=this.geometrySurface(key);
    this.geometryStage=null;this.geometryEls=new Map();
    if(!surface?.image){map.replaceChildren();return;}
    const {ref,width:sourceWidth,height:sourceHeight}=surface.image;
    const placement=surface.alignment?globalThis.SmartHomeClimateGeometry.imagePlacement(surface.image,surface.alignment):null;
    const width=placement?surface.alignment.aspect_ratio:sourceWidth,height=placement?1:sourceHeight;
    const stage=document.createElement('div');stage.className='geometry-stage';stage.style.aspectRatio=width+' / '+height;
    const img=document.createElement('img');img.className='geometry-image';img.alt='';img.width=sourceWidth;img.height=sourceHeight;
    if(placement){
      img.style.position='absolute';img.style.objectFit='contain';img.style.width=placement.width*100+'%';img.style.height=placement.height*100+'%';
      img.style.left=placement.left*100+'%';img.style.top=placement.top*100+'%';
    }
    const overlay=svgNode('svg',{viewBox:'0 0 '+width+' '+height,class:'geometry-overlay',role:'group','aria-label':'Temperature regions'});
    const imported=Object.entries(surface.bindings||{}).map(([region,target])=>({target,...surface.regions[region]}));
    const items=new Set([...Object.keys(surface.masks),...Object.keys(surface.markers),...imported.map(mask=>mask.target)]);
    const entries=[...items].map(id=>[id,{paths:[],marker:null}]);
    for(const [id,els] of entries){
      for(const mask of [...(surface.masks[id]||[]),...imported.filter(mask=>mask.target===id)]){
        const path=svgNode('path',{d:geometryPath(mask,width,height),'fill-rule':'evenodd',class:'geometry-mask','fill-opacity':0});
        overlay.append(path);els.paths.push(path);
      }
    }
    stage.append(img,overlay);
    for(const [id,els] of entries){
      const point=surface.markers[id];
      if(point){
        const marker=document.createElement('button');marker.className='geometry-marker';marker.type='button';
        marker.style.left=point[0]*100+'%';marker.style.top=point[1]*100+'%';
        // Keep the whole badge inside the image even when the anchor is exactly on an edge.
        marker.style.transform='translate('+(-point[0]*100)+'%, '+(-point[1]*100)+'%)';
        const name=document.createElement('span'),value=document.createElement('strong'),humid=document.createElement('span');
        marker.append(name,value,humid);stage.append(marker);els.marker={button:marker,name,value,humid};
      }
      this.geometryEls.set(id,els);
    }
    this.geometryStage=stage;map.replaceChildren(stage);
    const failed=()=>{
      if(this.geometryStage!==stage||this.floor!==key)return;
      stage.hidden=true;
      const msg=this.shadowRoot.querySelector('#registry-empty');msg.hidden=false;msg.textContent='Image could not be loaded. Check its Home Assistant image reference and dimensions.';
      if(key!=='overview'){this.mode='list';this.shadowRoot.querySelector('.modes').hidden=true;this.update();}
      else {map.hidden=true;this.shadowRoot.querySelector('.legend').hidden=true;}
    };
    img.onerror=failed;
    img.onload=()=>{
      if(!img.naturalWidth||!img.naturalHeight)return;
      const wrongRatio=placement
        ? img.naturalWidth*sourceHeight!==img.naturalHeight*sourceWidth
        : Math.abs((img.naturalWidth/img.naturalHeight)/(sourceWidth/sourceHeight)-1)>0.01;
      if(wrongRatio)failed();
    };
    img.src=ref;
    this.updateGeometry(key);
  }
  updateGeometry(key){
    if(!this.registry||!this.geometryEls)return;
    for(const [id,els] of this.geometryEls){
      const target=geometryTarget(key,id,this.floors,this.selections,this.humidityEntities,this._hass);
      if(!target)continue;
      const [,color,mask]=PALETTE[band(target.value)],text=target.name+' · '+fmt(target.value),selected=target.zone!==null&&target.zone===this.selected;
      const activate=()=>this.geometrySelect(target);
      for(const path of els.paths){
        path.setAttribute('fill',mask);path.setAttribute('fill-opacity',target.value===null?0:.34);
        path.setAttribute('stroke',selected?color:'none');path.setAttribute('stroke-width',selected?2:0);
        path.setAttribute('aria-label',text);
        if(target.interactive){path.setAttribute('role','button');path.setAttribute('tabindex',0);path.onclick=activate;path.onkeydown=e=>{if(e.key==='Enter'||e.key===' '){e.preventDefault();activate();}};}
        else {path.removeAttribute('role');path.removeAttribute('tabindex');path.onclick=null;path.onkeydown=null;}
      }
      if(els.marker){
        const {button,name,value,humid}=els.marker;
        name.textContent=target.name;value.textContent=fmt(target.value);value.style.color=color;
        humid.textContent=target.humidity===null?'':humidityText(target.humidity);humid.hidden=target.humidity===null;
        button.disabled=!target.interactive;button.onclick=activate;button.setAttribute('aria-label',text);
        button.setAttribute('aria-pressed',String(selected));
      }
    }
  }
  disconnectedCallback(){this.invalidateHistory();this.overviewToken={};this.overviewLoading=false;this.overviewAt=0;}
  connectedCallback(){if(this.selected&&!this.historyStarted)this.loadHistory();if(this.floor==='overview'&&this.config)this.refreshOverviewHistory();}
  getCardSize() {return this.floor==='overview'||this.mode==='map'?9:6;}
  static getConfigElement(){return document.createElement("smarthome-climate-editor");}
  static getStubConfig(){return {layout_version:2,zones:{}};}
  reading(zone) {return reading(zone,this.selections,this._hass);}
  closeDetails(){this.invalidateHistory();this.selected=null;this.update();}
  select(zone){if(!this.selections[zone]||this.selections[zone].source==='pending')return;if(this.selected===zone){this.closeDetails();return;}this.invalidateHistory();this.selected=zone;this.historyHours=24;this.historyEnd=null;this.update();this.loadHistory();this.shadowRoot.querySelector('#selected-name')?.scrollIntoView?.({block:'nearest',behavior:'smooth'});}
  invalidateHistory(){this.historyRequest++;this.historyStarted=false;this.historyData=null;}
  async loadHistory(){
    const panel=this.shadowRoot.querySelector('#history'), spec=this.selections?.[this.selected];
    if(!panel||!spec)return;
    const msg=panel.querySelector('#history-message');const plot=panel.querySelector('#history-plot');
    plot.replaceChildren();panel.querySelector('#history-cursor').textContent='';
    panel.querySelector('#history-hours').value=String(this.historyHours);
    const end=this.historyEnd??Date.now(), start=end-this.historyHours*3600000;
    panel.querySelector('#history-range').textContent=timeLabel(start,true)+' – '+timeLabel(end,true);
    if(spec.source!=='live'){this.historyStarted=true;msg.textContent='Nema stvarne povijesti za simulirane podatke.';return;}
    if(!this._hass?.callApi){this.historyStarted=false;msg.textContent='Čekam HA vezu…';return;}
    this.historyStarted=true;const request=++this.historyRequest;msg.textContent='Učitavanje povijesti…';
    try{
      const valve=valveSource(this.historyOptions,spec.entity);
      const response=await this._hass.callApi('GET',historyPath(spec.entity,valve,start,end));
      if(request!==this.historyRequest)return;
      const data=historyData(response,spec.entity,valve,start,end,this._hass?.config?.unit_system?.temperature);
      this.historyData=data;renderHistory(plot,panel.querySelector('#history-cursor'),data);
      msg.textContent=data.points.length?(data.valveKnown?'':'Nema zabilježenog statusa ventila; HVAC aktivnost nije status ventila.'):'Nema zabilježene povijesti za odabrani raspon.';
    }catch(e){if(request!==this.historyRequest)return;plot.replaceChildren();msg.textContent='Povijest nije dostupna. Pokušaj osvježiti.';}
  }
  changeHistory(hours){if(!HISTORY_HOURS.includes(hours))return;this.historyHours=hours;this.historyEnd=null;this.loadHistory();}
  render(){
    if(!this.config)return;
    const tabs=(this.registry||this.overview?'<button data-floor="overview">Overview</button>':'')+
      this.floorKeys.map(k=>'<button data-floor="'+chartEscape(k)+'">'+chartEscape(this.floors[k].label)+'</button>').join('');
    const overviewMetrics=this.floorKeys.map(k=>'<div class="overview-metric"><button data-floor="'+chartEscape(k)+'">'+chartEscape(this.floors[k].label)+'</button><strong id="overview-'+chartEscape(k)+'">—</strong><span id="overview-'+chartEscape(k)+'-source"></span></div>').join('')+
      (this.floorKeys.length===2?'<div class="overview-metric"><span>Razlika ('+chartEscape(this.floors[this.floorKeys[1]].label)+' − '+chartEscape(this.floors[this.floorKeys[0]].label)+')</span><strong id="overview-delta">—</strong><span id="overview-delta-source"></span></div>':'');
    const trendLegend=this.floorKeys.map((k,i)=>'<span style="color:'+trendColor(i)+'">● '+chartEscape(this.floors[k].label)+'</span>').join('');
    this.shadowRoot.innerHTML=`<style>
    :host{display:block;color:#F1F5F9;font-family:Arial, sans-serif;--muted:#A4B3C1} *{box-sizing:border-box} ha-card{display:block;overflow:hidden;background:@color:background@;border:1px solid @color:border@;border-radius:14px;color:#F1F5F9;padding:14px} .head{display:flex;justify-content:space-between;align-items:center;gap:8px;margin-bottom:15px}.eyebrow{font-size:10px;font-weight:700;letter-spacing:1.6px;color:@color:house@}.heading{font-size:23px;font-weight:700;margin:3px 0}.sub{font-size:12px;color:var(--muted)}.status{font-size:11px;font-weight:700;color:@color:solar@;border:1px solid @color:border@;border-radius:6px;padding:6px 8px;white-space:nowrap}.toggle{display:flex;background:@color:surface@;border:1px solid @color:border@;border-radius:9px;padding:3px;gap:3px;margin:12px 0}button{font:inherit;color:inherit;cursor:pointer;touch-action:manipulation;border:0;background:none;border-radius:6px;min-height:44px}button:focus-visible,.zone:focus-visible{outline:2px solid @color:house@;outline-offset:2px}.toggle button{flex:1;color:#A4B3C1;font-weight:600;font-size:14px}.toggle button[aria-pressed=true]{background:#253E4B;color:@color:house@}.metrics{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:6px;align-items:stretch}.metric{background:@color:surface@;border:1px solid @color:border@;border-radius:8px;padding:5px;min-width:0;container-type:inline-size}.distribution-head{display:flex;align-items:flex-start;justify-content:space-between;gap:2px;min-height:35px}.distribution-name{display:flex;align-items:center;gap:2px;white-space:nowrap;font-size:11px;font-weight:600;color:#D8E2EA;padding-top:1px}.distribution-name svg{width:14px;height:14px;flex-shrink:0;fill:none;stroke:currentColor;stroke-width:1.8;stroke-linecap:round;stroke-linejoin:round}.distribution-values{text-align:right;white-space:nowrap;line-height:1;display:flex;flex-direction:column;gap:1px;font-variant-numeric:tabular-nums}.distribution-values strong{display:block;font-size:23px;line-height:1;font-weight:700}.distribution-values span{font-size:11px;line-height:1;color:var(--muted)}.distribution-plot{display:block;width:100%;height:auto;max-width:300px;margin:0 auto;overflow:visible}.distribution-room-label{fill:#D8E2EA;font-size:10px;text-anchor:middle;font-weight:500}.distribution-axis-label{fill:#A4B3C1;font-size:10px;text-anchor:middle}.distribution-empty{font-size:11px;color:var(--muted);text-align:center;padding:24px 0}@container (max-width:142px){.distribution-name{font-size:10px}.distribution-name svg{width:12px;height:12px}.distribution-values strong{font-size:21px}.distribution-values span{font-size:10px}}.map-wrap{background:@color:background@;margin-top:9px;border:1px solid @color:border@;border-radius:8px;overflow:hidden}.map-wrap svg{display:block;width:100%;max-width:680px;margin:auto;height:auto;font-family:Arial,sans-serif}.room-label,.room-temp{pointer-events:none}.room-temp{font-weight:700}.zone{cursor:pointer}.zone.selected{stroke:#F1F5F9;stroke-width:4}.legend{display:flex;justify-content:center;flex-wrap:wrap;gap:7px 10px;font-size:11px;color:var(--muted);margin:10px 0 14px}.legend span{white-space:nowrap}.dot{height:9px;width:9px;border-radius:50%;display:inline-block;margin-right:4px}.section{font-size:14px;font-weight:700;margin:15px 0 8px}.rows{display:grid;grid-template-columns:repeat(auto-fit,minmax(145px,1fr));gap:6px}.row{background:@color:surface@;border:1px solid @color:border@;text-align:left;padding:10px;display:flex;justify-content:space-between;align-items:center;gap:5px;min-height:51px}.row[aria-pressed=true]{border-color:@color:house@}.row .name{font-size:12px;overflow-wrap:anywhere;min-width:0}.row .source{display:block;font-size:10px;color:var(--muted);margin-top:4px}.metric-title{font-size:11px;color:var(--muted);margin:8px 0 4px}.zone[data-status=demo]{stroke-dasharray:5 3}.zone[data-status=pending]{cursor:default;stroke-dasharray:none}.zone[data-status=unavailable]{stroke:#FCA5A5;stroke-dasharray:6 3}.zone.selected{stroke:#F1F5F9;stroke-width:4}.selection{flex-wrap:wrap}.selection-info{width:100%;font-size:12px;line-height:1.6;overflow-wrap:anywhere}.history{width:100%;min-width:0;border-top:1px solid @color:border@;padding-top:10px}.history-controls{display:flex;align-items:center;gap:8px;margin:6px 0}.history-controls label{font-size:12px;color:var(--muted)}.history-controls select{flex:1;min-width:0;min-height:44px;background:@color:header@;color:#F1F5F9;border:1px solid @color:border@;border-radius:6px;padding:0 8px;font:inherit}.icon-button{display:inline-flex;align-items:center;justify-content:center;width:44px;min-width:44px;min-height:44px;padding:0!important}.icon-button svg{width:20px;height:20px;fill:none;stroke:currentColor;stroke-width:1.8;stroke-linecap:round;stroke-linejoin:round}.detail-head{width:100%;display:flex;align-items:center;justify-content:space-between;gap:8px}.detail-head .detail-values{display:flex;align-items:baseline;gap:10px;flex-wrap:wrap}.detail-humidity{color:@color:house@;font-size:15px}.detail-actions{display:flex;align-items:center;gap:6px}.row .readings{text-align:right;display:flex;flex-direction:column;gap:3px;flex-shrink:0}.row .humidity{color:@color:house@;font-size:12px}.row strong{font-variant-numeric:tabular-nums}.room-humidity{font-variant-numeric:tabular-nums}.history-plot{width:100%;overflow:hidden}.history-plot svg{display:block;width:100%;height:auto;touch-action:pan-y}.history-label{font-size:11px;color:var(--muted);line-height:1.6}.history-legend{display:flex;gap:12px;flex-wrap:wrap;font-size:11px;margin:6px 0}.history-legend span{white-space:nowrap}.status-key{font-size:11px;color:var(--muted);line-height:1.5;text-align:center}.row strong{white-space:nowrap;font-size:20px; font-variant-numeric:tabular-nums}.selection{margin:10px 0 0;background:@color:surface@;border:1px solid @color:border@;padding:10px;border-radius:8px;display:flex;align-items:center;justify-content:space-between;gap:8px}.selection button{border:1px solid @color:border@;padding:0 10px;color:@color:house@;font-size:12px}.selection button:disabled{cursor:default;color:#A4B3C1}.selection strong{font-size:22px}.foot{font-size:11px;color:var(--muted);margin-top:12px;line-height:1.5}[hidden]{display:none!important}.room-label{display:inline;pointer-events:none}.room-label.measured-label{font-size:26px;font-weight:600;fill:#D8E2EA}.room-label.compact-label{font-size:16px}.room-label.measured-label.compact-label{font-size:18px}@container (max-width:480px){.room-label{display:inline}.room-label.measured-label:not(.compact-label){font-size:26px}.room-temp{font-size:32px;paint-order:stroke;stroke:@color:background@;stroke-width:2px;stroke-linejoin:round}} @container (max-width:290px){.metrics{grid-template-columns:1fr}} .layout{container-type:inline-size}@media(max-width:360px){ha-card{padding:10px}.rows{grid-template-columns:1fr}}
     .floors{flex-wrap:wrap}.floors button{min-width:80px;overflow-wrap:anywhere}.overview-summary{display:grid;grid-template-columns:repeat(auto-fit,minmax(95px,1fr));gap:6px;margin-top:8px}.overview-metric{background:@color:surface@;border:1px solid @color:border@;border-radius:8px;padding:8px;min-width:0;text-align:center}.overview-metric strong{display:block;font-size:23px;margin:6px 0;font-variant-numeric:tabular-nums}.overview-metric span{display:block;font-size:11px;color:#A4B3C1}.overview-zone{cursor:pointer;transition:fill .2s,fill-opacity .2s}.overview-zone:focus-visible{stroke:#F1F5F9;stroke-width:4;outline:none}.overview-plot svg{display:block;width:100%;height:auto}.overview-history{margin-top:12px;padding:10px;background:@color:surface@;border:1px solid @color:border@;border-radius:8px}
     .geometry-stage{position:relative;width:100%;max-width:680px;margin:auto;overflow:hidden}.geometry-image{width:100%;height:100%;display:block;object-fit:fill}.map-wrap .geometry-overlay{position:absolute;inset:0;width:100%;height:100%;max-width:none;pointer-events:none}.geometry-mask[role=button]{cursor:pointer;pointer-events:visibleFill}.geometry-mask:focus-visible{stroke:#F1F5F9;stroke-width:3;outline:none}.geometry-marker{position:absolute;display:flex;flex-direction:column;align-items:center;justify-content:center;gap:2px;background:@color:background@;border:1px solid @color:border@;padding:5px 7px;min-height:32px;max-width:45%;line-height:1.05;font-size:11px;overflow-wrap:anywhere;text-align:center;color:#F1F5F9}.geometry-marker strong{font-size:16px;font-variant-numeric:tabular-nums}.geometry-marker[aria-pressed=true]{border-color:@color:house@}.geometry-marker:disabled{cursor:default}
    </style><ha-card><div class="layout"><div class="head"><div><div class="eyebrow">SMARTHOME / CLIMATE LAB</div><div class="heading">Klimatizacija</div><div class="sub">Pregled temperatura po zonama</div></div><div class="status" id="card-status">—</div></div><div class="toggle floors" aria-label="Etaža">${tabs}</div><div id="overview-metrics" class="overview-summary" hidden>${overviewMetrics}</div><div id="registry-empty" class="sub" hidden></div><div id="live-metrics" hidden><div class="metric-title" id="live-title"></div><div class="metrics"><div class="metric" id="live-temperature"></div><div class="metric" id="live-humidity"></div></div></div><div id="demo-metrics" hidden><div class="metric-title" id="demo-title"></div><div class="metrics"><div class="metric" id="demo-temperature"></div><div class="metric" id="demo-humidity"></div></div></div><div class="toggle modes" aria-label="Prikaz"><button data-mode="map">Tlocrt</button><button data-mode="list">Popis</button></div><div class="map-wrap"></div><div class="legend"></div><section id="overview-history" class="overview-history" hidden><div class="section">Temperature etaža · 24 h</div><div class="history-legend">${trendLegend}</div><div id="overview-plot" class="overview-plot"></div><div id="overview-message" class="history-label" role="status"></div></section><div class="status-key">Neutralne prostorije nemaju dodijeljeno mjerenje · ! = nedostupno · isprekidani rub = demo</div><section id="measurement-list" hidden><div class="section">Prostorije s mjerenjem</div><div class="rows"></div></section><div class="sub" id="empty-zones" hidden>Nema dodijeljenih mjerenja na ovom katu.</div><div class="selection" hidden><div class="detail-head"><div><div class="sub" id="selected-name"></div><div class="detail-values"><strong id="selected-temp"></strong><span id="selected-humidity" class="detail-humidity" hidden></span></div></div><div class="detail-actions"><span class="sub" id="selected-source"></span><button class="icon-button" id="close-details" aria-label="Zatvori detalje" title="Zatvori detalje"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M6 6l12 12M18 6L6 18"/></svg></button></div></div><div class="selection-info" id="selected-info"></div><section class="history" id="history" aria-label="Povijest termostata"><div class="section">Povijest</div><div class="history-controls"><label for="history-hours">Vremenska baza</label><select id="history-hours" aria-label="Vremenska baza">${HISTORY_HOURS.map(h=>`<option value="${h}">${h===168?'7 dana':h+' h'}</option>`).join('')}</select><button class="icon-button" id="history-now" title="Osvježi" aria-label="Osvježi povijest"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M20 6v5h-5M20 11a8 8 0 1 0-1 6"/></svg></button></div><div class="history-label" id="history-range"></div><div class="history-legend"><span style="color:@color:house@">● Stvarna °C</span><span style="color:@color:solar@">– – Zadana °C</span><span style="color:@color:grid@">■ Ventil</span><span style="color:@color:battery@">■ HVAC aktivnost</span></div><div class="history-plot" id="history-plot"></div><div class="history-label" id="history-cursor" aria-live="polite"></div><div class="history-label" id="history-message" role="status"></div></section></div><div class="foot">Samo očitanja · bez upravljanja uređajima. LIVE temperatura pripada povezanom termostatu, ne nužno svakoj prostoriji zasebno. LIVE statistika računa svaki entitet jednom po katu; DEMO statistika je zasebna.</div></div></ha-card>`;
    this.shadowRoot.querySelectorAll('[data-floor]').forEach(b=>b.onclick=()=>this.showFloor(b.dataset.floor));
    this.shadowRoot.querySelectorAll('[data-mode]').forEach(b=>b.onclick=()=>{this.mode=b.dataset.mode;this.update();});
    this.shadowRoot.querySelector('#close-details').onclick=()=>this.closeDetails();
    this.shadowRoot.querySelector('#history-hours').onchange=e=>this.changeHistory(Number(e.target.value));
    this.shadowRoot.querySelector('#history-now').onclick=()=>{this.historyEnd=null;this.loadHistory();};
    const labels=CLIMATE_LABELS;
    this.shadowRoot.querySelector('.legend').innerHTML=labels.map((l,i)=>`<span><i class="dot" style="background:${PALETTE[i][2]};border:1px solid #718394"></i>${l.replace('<','&lt;')}</span>`).join('');
    this.showFloor(this.floor);
  }
  showFloor(key){
    if(key!=='overview'&&!own(this.floors,key))return;
    this.invalidateHistory();this.selected=null;this.floor=key;this.geometryStage=null;
    const q=s=>this.shadowRoot.querySelector(s), overview=key==='overview';
    const image=this.registry&&this.geometryHasImage(key);
    q('#overview-metrics').hidden=!overview;q('#overview-history').hidden=!overview;q('.modes').hidden=overview||(this.registry&&!image);
    q('#registry-empty').hidden=!this.registry||image;
    if(this.registry)q('#registry-empty').textContent=overview?(this.floorKeys.length?'House image is not configured.':'Add floors in Home Assistant settings (Areas, labels & zones).'):'Floor plan is not configured.';
    if(overview){
      for(const s of ['#live-metrics','#demo-metrics','#measurement-list','#empty-zones','.selection','.status-key'])q(s).hidden=true;
      q('.map-wrap').hidden=!this.overview&&!image;q('.legend').hidden=!this.overview&&!image;
      this.buildOverview();this.update();
    }else this.buildFloor();
  }
  buildOverview(){
    if(this.registry){this.overviewEls=new Map();this.buildGeometry('overview');return;}
    if(!this.overview){this.overviewEls=new Map();this.shadowRoot.querySelector('.map-wrap').replaceChildren();return;}
    const height=this.overview.height??1024;
    const s=svgNode('svg',{viewBox:'0 0 1536 '+height,role:'group','aria-label':'Temperaturne zone kuće'});
    s.append(svgNode('image',{width:1536,height,href:this.overview.image,'pointer-events':'none'}));
    this.overviewEls=new Map();
    for(const k of ['first','ground']){
      const area=svgNode('path',{d:this.overview.paths[k],'fill-rule':'evenodd','fill-opacity':0,fill:'#A4B3C1',class:'overview-zone',role:'button',tabindex:0});
      area.onclick=()=>this.showFloor(k);area.onkeydown=e=>{if(e.key==='Enter'||e.key===' '){e.preventDefault();this.showFloor(k);}};
      s.append(area);this.overviewEls.set(k,{area});
    }
    for(const k of ['first','ground']){
      const g=svgNode('g',{transform:height===1152?(k==='first'?'translate(1129 250)':'translate(436 596)'):(k==='first'?'translate(1115 215)':'translate(435 538)'),'text-anchor':'middle','pointer-events':'none'});
      const w=k==='first'?400:560;
      const rect=svgNode('rect',{x:-w/2,y:-47,width:w,height:94,rx:16,fill:'@color:background@','stroke-width':3,stroke:'#A4B3C1'});
      const label=svgNode('text',{y:19,'font-size':56,'font-weight':700,fill:'#A4B3C1'});
      g.append(rect,label);s.append(g);Object.assign(this.overviewEls.get(k),{rect,label});
    }
    this.shadowRoot.querySelector('.map-wrap').replaceChildren(s);
  }
  updateOverview(){
    const q=s=>this.shadowRoot.querySelector(s);
    this.shadowRoot.querySelectorAll('[data-floor]').forEach(b=>b.setAttribute('aria-pressed',String(b.dataset.floor===this.floor)));
    const summaries=Object.fromEntries(this.floorKeys.map(k=>[k,overviewSummary(k,this.selections,this._hass,this.floors)]));
    const byId=id=>this.shadowRoot.getElementById(id);
    for(const k of this.floorKeys){
      const v=summaries[k],[,color,mask]=PALETTE[band(v.avg)],name=this.floors[k].label,els=this.overviewEls.get(k);
      const source=v.source==='pending'?'Nema mjerenja':SOURCE_LABEL[v.source]+' · '+v.count+'/'+v.total;
      if(els){const {area,rect,label}=els;
      area.setAttribute('fill',mask);area.setAttribute('fill-opacity',v.avg===null?0:.34);
      area.setAttribute('stroke-dasharray',v.source==='demo'?'6 4':'none');area.setAttribute('stroke',v.source==='demo'?color:'none');
      area.setAttribute('aria-label',name+' '+fmt(v.avg)+' '+source+'; otvori tlocrt');
      rect.setAttribute('stroke',color);label.setAttribute('fill',color);label.textContent=name+' · '+fmt(v.avg);}
      byId('overview-'+k).textContent=fmt(v.avg);byId('overview-'+k).style.color=color;byId('overview-'+k+'-source').textContent=source;
    }
    if(this.floorKeys.length===2){const [a,b]=this.floorKeys.map(k=>summaries[k]),delta=overviewDelta(a,b),rounded=delta===null?null:Math.round(delta*10)/10;
    q('#overview-delta').textContent=rounded===null?'—':(rounded>0?'+':'')+fmt(rounded);
    q('#overview-delta-source').textContent=delta===null?'Nema usporedivih podataka':SOURCE_LABEL[a.source];}
    const sources=new Set(Object.values(summaries).map(v=>v.source).filter(s=>s!=='pending'));
    q('#card-status').textContent=sources.size>1?'MIXED':sources.size===1?SOURCE_LABEL[[...sources][0]]:'BEZ MJERENJA';
    if(this.registry)this.updateGeometry('overview');this.refreshOverviewHistory();
  }
  refreshOverviewHistory(){
    const ids=[...new Set(this.floorKeys.flatMap(k=>overviewIds(k,this.selections,this.floors)))];
    if(!ids.length){this.drawOverviewHistory('Nema stvarne povijesti za simulirane ili nedodijeljene podatke.');return;}
    if(!this._hass?.callApi){this.drawOverviewHistory('Čekam HA vezu…');return;}
    if(this.overviewLoading||Date.now()-this.overviewAt<300000){this.drawOverviewHistory(this.overviewLoading?'Učitavanje povijesti…':this.overviewMessage);return;}
    const end=Date.now(),start=end-OVERVIEW_SPAN,token={};
    this.overviewToken=token;this.overviewAt=end;this.overviewLoading=true;this.drawOverviewHistory('Učitavanje povijesti…');
    Promise.resolve().then(()=>this._hass.callApi('GET',overviewHistoryPath(ids,start,end))).then(response=>{
      if(this.overviewToken!==token)return;
      const series=overviewSeries(response,this.selections,start,end,this._hass?.config?.unit_system?.temperature,this.floors);
      this.overviewData={start,end,series};
      this.overviewMessage=this.floorKeys.some(k=>series[k].some(p=>p.actual!==null))?'LIVE · prosjek dostupnih jedinstvenih termostata po etaži.':'Nema zabilježenih temperatura u posljednja 24 sata.';
    }).catch(()=>{
      if(this.overviewToken!==token)return;
      this.overviewMessage='Povijest nije dostupna.'+(this.overviewData?' Prikazani su posljednji učitani podaci.':'');
    }).finally(()=>{
      if(this.overviewToken!==token)return;
      this.overviewLoading=false;if(this.floor==='overview')this.drawOverviewHistory(this.overviewMessage);
    });
  }
  drawOverviewHistory(message){
    this.shadowRoot.querySelector('#overview-message').textContent=message||'';
    const host=this.shadowRoot.querySelector('#overview-plot');
    if(this.overviewRendered!==this.overviewData||!host.firstChild){
      renderOverviewTrend(host,this.overviewData);this.overviewRendered=this.overviewData;
    }
  }
  buildFloor(){
    const f=this.floors[this.floor],map=this.shadowRoot.querySelector('.map-wrap');map.innerHTML=f.svg||'';
    if(this.registry){
      this.mode=this.geometryHasImage(this.floor)?'map':'list';
      if(this.geometryHasImage(this.floor))this.buildGeometry(this.floor);else{this.geometryStage=null;this.geometryEls=new Map();}
    }
    const rows=this.shadowRoot.querySelector('.rows');rows.replaceChildren();
    this.zoneEls=new Map();
    for(const zone of f.zones){
      const area=map.querySelector(`[id="zone.${zone.id}"]`),temp=map.querySelector(`[id="temp.${zone.id}"]`);
      const mapped=this.selections[zone.id]&&this.selections[zone.id].source!=='pending';
      // Original label is immediately before each temperature node in both shared SVGs.
      const label=temp?.previousElementSibling;
      if(label?.classList.contains('room-label'))label.classList.toggle('measured-label',!!mapped);
      if(!mapped&&!this.registry){area.removeAttribute('tabindex');area.removeAttribute('role');area.removeAttribute('aria-label');temp.textContent='';this.zoneEls.set(zone.id,{area,temp});continue;}
      if(area){area.onclick=()=>this.select(zone.id);area.onkeydown=e=>{if(e.key==='Enter'||e.key===' '){e.preventDefault();this.select(zone.id);}};}
      const btn=document.createElement('button');btn.className='row';const name=document.createElement('span');name.className='name';name.textContent=zone.name;const src=document.createElement('span');src.className='source';name.append(src);const val=document.createElement('strong');const values=document.createElement('span');values.className='readings';const humid=document.createElement('span');humid.className='humidity';values.append(val,humid);btn.append(name,values);btn.onclick=()=>this.select(zone.id);btn.disabled=!mapped;rows.append(btn);this.zoneEls.set(zone.id,{area,temp,btn,val,src,humid,...(temp?mapMeasurements(temp):{})});
    }this.update();
  }
  update(){
    if(this.floor==='overview'){if(this.overviewEls)this.updateOverview();return;}
    if(!this.zoneEls)return;
    const q=s=>this.shadowRoot.querySelector(s);const f=this.floors[this.floor];
    const readings=f.zones.map(z=>this.reading(z)), counts={live:0,demo:0,pending:0,unavailable:0};
    for(const r of readings) counts[r.status]++;
    const kinds=Object.keys(counts).filter(k=>k!=='pending'&&counts[k]>0);
    q('#card-status').textContent=kinds.length===0?'BEZ MJERENJA':kinds.length===1?SOURCE_LABEL[kinds[0]]:'MIXED';
    q('#empty-zones').hidden=kinds.length>0||(this.registry&&f.zones.length>0);
    this.shadowRoot.querySelectorAll('[data-floor]').forEach(b=>b.setAttribute('aria-pressed',String(b.dataset.floor===this.floor)));
    this.shadowRoot.querySelectorAll('[data-mode]').forEach(b=>b.setAttribute('aria-pressed',String(b.dataset.mode===this.mode)));
    const list=this.mode==='list';
    q('.map-wrap').hidden=list;q('.legend').hidden=list;q('.status-key').hidden=list;q('#measurement-list').hidden=!list;
    for(const [i,zone] of f.zones.entries()){
      const r=readings[i], presentation=zonePresentation(r), [fill,color]=presentation.colors, els=this.zoneEls.get(zone.id), {area,temp,btn,val,src,humid}=els;
      const selected=this.selected===zone.id, displayed=presentation.temperatureText;
      if(area){area.setAttribute('fill',fill);area.setAttribute('data-status',r.status);area.classList.toggle('selected',selected&&presentation.mapped);}
      if(temp){temp.setAttribute('fill',color);temp.textContent=displayed;}
      if(!presentation.mapped){if(btn){val.textContent='—';src.textContent=SOURCE_LABEL.pending;humid.hidden=true;}continue;}
      const h=roomHumidity(zone,r,this.selections,this.humidityEntities,this._hass);
      if(temp)setMapMeasurements(els,r,h,color);humid.hidden=h===null;humid.textContent=h===null?'':'Vlažnost '+humidityText(h);
      const stateText=r.mode===null?'':' · '+labelFor(MODE_LABEL,r.mode)+(r.action===null?'':' / '+labelFor(ACTION_LABEL,r.action));
      area?.setAttribute('aria-label',zone.name+': '+SOURCE_LABEL[r.status]+' '+fmt(r.value)+(h===null?'':' · Vlažnost '+humidityText(h))+stateText);
      area?.setAttribute('aria-pressed',String(selected));
      val.textContent=displayed;val.style.color=color;
      src.textContent=SOURCE_LABEL[r.status]+stateText;src.style.color=r.status==='unavailable'?color:'';
      btn.setAttribute('aria-pressed',String(selected));
    }
    if(this.registry)this.updateGeometry(this.floor);
    const summaries=floorDistributions(f.zones,readings,this.selections,this.humidityEntities,this._hass);
    for(const key of ['live','demo']){
      const {temperature,humidity}=summaries[key];q('#'+key+'-metrics').hidden=temperature.count+humidity.count===0;
      q('#'+key+'-title').textContent=key==='live'?'LIVE · '+temperature.count+' temp. · '+humidity.count+' vlaga':'DEMO · Zone: '+temperature.count;
      for(const [kind,stats] of Object.entries(summaries[key])){
        const el=q('#'+key+'-'+kind),markup=distributionMarkup(stats,kind);
        if(el.innerHTML!==markup)el.innerHTML=markup;
      }
    }
    const idx=f.zones.findIndex((z,i)=>z.id===this.selected&&zonePresentation(readings[i]).mapped);q('.selection').hidden=idx<0;
    if(idx>=0){
      const chosen=f.zones[idx],r=readings[idx];
      q('#selected-name').textContent=chosen.name;q('#selected-temp').textContent=fmt(r.value);q('#selected-temp').style.color=statusStyle(r)[1];
      q('#selected-source').textContent=SOURCE_LABEL[r.status];
      const h=roomHumidity(chosen,r,this.selections,this.humidityEntities,this._hass);q('#selected-humidity').hidden=h===null;q('#selected-humidity').textContent=h===null?'':'Vlažnost '+humidityText(h);
      const info=q('#selected-info');info.replaceChildren();
      const line=(label,value)=>{const div=document.createElement('div');div.textContent=label+value;info.append(div);};
      if(r.entity){line('Izvor: ',r.entity);const group=Object.values(this.floors).flatMap(f=>f.zones.filter(z=>this.selections[z.id]?.entity===r.entity).map(z=>z.name+' ('+f.label+')'));
        if(group.length>1)line('Zajednički izvor: ',group.join(', '));}
      if(r.mode!==null){line('Način rada: ',labelFor(MODE_LABEL,r.mode));line('Aktivnost: ',labelFor(ACTION_LABEL,r.action));line('Zadana temperatura: ',fmt(r.target));}
      if(r.entity){const valve=valveSource(this.historyOptions,r.entity);const v=currentValve(this._hass?.states,r.entity,valve);line('Izlaz ventila: ',v??'Nema potvrđenog podatka');}
      if(r.status==='pending')line('','Termostat još nije potvrđen.');
      if(r.status==='demo')line('','Simulirana temperatura.');
      if(r.status==='unavailable')line('','Očitanje nije dostupno.');
    }
  }
}
if(!customElements.get('smarthome-climate-card'))customElements.define('smarthome-climate-card',SmartHomeClimateCard);
window.customCards=window.customCards||[];window.customCards.push({type:'smarthome-climate-card',name:'SmartHome Climate Lab',description:'Read-only temperature floor plan with mobile zone overview'});
