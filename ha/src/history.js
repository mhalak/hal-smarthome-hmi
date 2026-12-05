// HA-only read-only history. No external library, credentials, or service calls.
const HISTORY_HOURS=[1,3,6,12,24,48,168];
function historyConfig(config){
  if(config===undefined)return {valves:Object.create(null)};
  if(!mapping(config))throw Error('history must be a mapping');
  const valves=Object.create(null);
  if(config.valves!==undefined&&!mapping(config.valves))throw Error('history.valves must be a mapping');
  for(const [id,spec] of Object.entries(config.valves||{})){
    if(!entityId(id)||!mapping(spec))throw Error('Invalid history valve source: '+id);
    if(own(spec,'attribute')===own(spec,'entity'))throw Error('Select exactly one valve attribute or entity');
    if(own(spec,'attribute')&&(typeof spec.attribute!=='string'||!spec.attribute.trim()||spec.attribute.length>128))throw Error('Invalid valve attribute');
    if(own(spec,'entity')&&(typeof spec.entity!=='string'||!/^(switch|binary_sensor|sensor)\.[a-z0-9_]+$/.test(spec.entity)||spec.entity===id))throw Error('Invalid valve entity');
    valves[id]={...spec};
  }
  return {valves};
}
function valveSource(options,entity){return options.valves[entity]||null;}
function historyPath(entity,valve,start,end){
  const ids=[entity,...(valve?.entity?[valve.entity]:[])];
  return 'history/period/'+encodeURIComponent(new Date(start).toISOString())+'?filter_entity_id='+encodeURIComponent(ids.join(','))+'&end_time='+encodeURIComponent(new Date(end).toISOString())+'&significant_changes_only=0';
}
function available(state){return !!state&&state.state!=null&&!['unknown','unavailable'].includes(state.state);}
function valveValue(raw){
  if(typeof raw==='boolean')return raw?'on':'off';
  if(typeof raw==='number')return Number.isFinite(raw)?String(raw):null;
  if(typeof raw!=='string'||!raw.trim()||['unknown','unavailable','none','null'].includes(raw.trim().toLowerCase()))return null;
  return raw.trim().slice(0,80);
}
function valveAttribute(state,spec){
  if(!available(state))return null;
  const a=state.attributes||{};
  if(spec?.attribute)return valveValue(own(a,spec.attribute)?a[spec.attribute]:null);
  // Only the exact semantic attribute requested by the owner, not HVAC demand.
  const key=Object.keys(a).find(k=>k.toLowerCase().replace(/[\s_-]+/g,'_')==='output_valve_status');
  return key?valveValue(a[key]):null;
}
function currentValve(states,entity,spec){
  if(spec?.entity)return available(states?.[spec.entity])?valveValue(states[spec.entity].state):null;
  return valveAttribute(states?.[entity],spec);
}
function historyData(response,entity,valve,start,end,defaultUnit){
  if(!Array.isArray(response))throw Error('Unexpected history response');
  const events=[];
  const ids=new Set([entity,valve?.entity].filter(Boolean));
  for(const series of response){
    if(!Array.isArray(series))continue;
    for(const state of series){
      if(!state||!ids.has(state.entity_id))continue;
      const t=Date.parse(state.last_updated||state.last_changed);
      if(!Number.isFinite(t)||t>end)continue;
      events.push({t,id:state.entity_id,state});
    }
  }
  events.sort((a,b)=>a.t-b.t);
  let actual=null,target=null,action=null,output=null;
  const points=[];
  function apply(e){
    const s=e.state;
    if(e.id===entity){
      const climate=entity.startsWith('climate.'), a=s.attributes||{};
      const unit=climate?(a.temperature_unit||a.unit_of_measurement||defaultUnit):a.unit_of_measurement;
      actual=available(s)?degrees(climate?a.current_temperature:s.state,unit):null;
      target=climate&&available(s)?degrees(a.temperature,unit):null;
      action=climate&&available(s)?valveValue(a.hvac_action):null;
      if(!valve?.entity)output=valveAttribute(s,valve);
    }else output=available(s)?valveValue(s.state):null;
  }
  const snap=t=>({t,actual,target,action,valve:output});
  const push=t=>{const p=snap(t);if(points.length&&points.at(-1).t===t)points[points.length-1]=p;else points.push(p);};
  let i=0;
  while(i<events.length&&events[i].t<=start)apply(events[i++]);
  if(i>0)push(start);
  for(;i<events.length;i++){apply(events[i]);push(events[i].t);}
  // Never extend a value before the first recorded sample. Last state persists until the next event.
  if(points.length&&points.at(-1).t<end)push(end);
  return {start,end,points,valveKnown:points.some(p=>p.valve!==null),actionKnown:points.some(p=>p.action!==null)};
}
function timeLabel(t,full=false){
  return new Intl.DateTimeFormat('hr-HR',full?{day:'2-digit',month:'2-digit',hour:'2-digit',minute:'2-digit'}:{hour:'2-digit',minute:'2-digit'}).format(new Date(t));
}
function pointAt(points,t){
  let lo=0,hi=points.length;
  while(lo<hi){const mid=(lo+hi)>>1;if(points[mid].t<=t)lo=mid+1;else hi=mid;}
  return lo?points[lo-1]:null;
}
function stepPath(points,key,x,y){
  let prev=null,path='';
  for(const p of points){
    const value=p[key];
    if(prev!==null){path+='H'+x(p.t).toFixed(2);if(value!==null)path+='V'+y(value).toFixed(2);}
    else if(value!==null)path+='M'+x(p.t).toFixed(2)+' '+y(value).toFixed(2);
    prev=value;
  }
  return path;
}
function timelineSegments(points,key){
  const out=[];
  for(let i=0;i+1<points.length;i++){
    const a=points[i],b=points[i+1],value=a[key];
    if(value===null||b.t<=a.t)continue;
    if(out.length&&out.at(-1).value===value&&out.at(-1).end===a.t)out.at(-1).end=b.t;
    else out.push({start:a.t,end:b.t,value});
  }
  return out;
}
function renderHistory(host,cursor,data){
  host.replaceChildren();cursor.textContent='';
  if(!data.points.length)return;
  const ns='http://www.w3.org/2000/svg',svg=document.createElementNS(ns,'svg');
  const W=560,H=300,left=48,right=548,top=18,bottom=176;
  svg.setAttribute('viewBox','0 0 '+W+' '+H);svg.setAttribute('role','img');svg.setAttribute('aria-label','Povijest temperature, ventila i HVAC aktivnosti');
  const add=(tag,attrs,text)=>{const node=document.createElementNS(ns,tag);for(const [k,v] of Object.entries(attrs))node.setAttribute(k,String(v));if(text!==undefined)node.textContent=text;svg.append(node);return node;};
  const x=t=>left+(right-left)*Math.max(0,Math.min(1,(t-data.start)/(data.end-data.start)));
  let min=Infinity,max=-Infinity;
  for(const p of data.points)for(const v of [p.actual,p.target])if(v!==null){min=Math.min(min,v);max=Math.max(max,v);}
  const hasTemp=Number.isFinite(min);
  if(!hasTemp){min=0;max=1;}else{min=Math.floor(min-0.5);max=Math.ceil(max+0.5);if(max-min<2)max=min+2;}
  const y=v=>bottom-(v-min)/(max-min)*(bottom-top);
  for(let i=0;i<=4;i++){
    const v=min+(max-min)*i/4,yy=y(v);
    add('line',{x1:left,y1:yy,x2:right,y2:yy,stroke:'#344251','stroke-width':1});
    if(hasTemp)add('text',{x:left-5,y:yy+4,'text-anchor':'end',fill:'#A4B3C1','font-size':11},v.toFixed(1)+'°');
  }
  if(!hasTemp)add('text',{x:(left+right)/2,y:100,'text-anchor':'middle',fill:'#A4B3C1','font-size':13},'Nema zabilježene temperature');
  for(const [key,color,dash] of [['actual','@color:house@',''],['target','@color:solar@','6 4']]){
    const d=stepPath(data.points,key,x,y);
    if(d)add('path',{d,fill:'none',stroke:color,'stroke-width':2.5,'stroke-dasharray':dash,'stroke-linejoin':'round'});
  }
  // State tracks share the time axis. Gaps mean unknown; inactive is outlined, not a missing sample.
  const inactive=v=>['off','closed','0','false','idle','inactive','zatvoren','isključen'].includes(v.toLowerCase());
  for(const [key,yy,color,label] of [['valve',199,'@color:grid@','Izlaz ventila'],['action',236,'@color:battery@','HVAC aktivnost']]){
    add('text',{x:left,y:yy-5,fill:'#A4B3C1','font-size':11},label);
    add('rect',{x:left,y:yy,width:right-left,height:18,rx:3,fill:'@color:surface@',stroke:'@color:border@'});
    for(const seg of timelineSegments(data.points,key)){
      const isOff=inactive(seg.value);
      const node=add('rect',{x:x(seg.start),y:yy+1,width:Math.max(0,x(seg.end)-x(seg.start)),height:16,fill:isOff?'none':color,'fill-opacity':0.63,stroke:color,'stroke-width':1});
      const title=document.createElementNS(ns,'title');title.textContent=seg.value;node.append(title);
    }
    if(!data.points.some(p=>p[key]!==null))add('text',{x:(left+right)/2,y:yy+13,'text-anchor':'middle',fill:'#A4B3C1','font-size':11},'Nema podataka');
  }
  for(let i=0;i<=4;i++){
    const t=data.start+(data.end-data.start)*i/4;
    add('text',{x:x(t),y:278,fill:'#A4B3C1','font-size':11,'text-anchor':i===0?'start':i===4?'end':'middle'},timeLabel(t,data.end-data.start>86400000));
  }
  const marker=add('line',{x1:left,x2:left,y1:top,y2:254,stroke:'#F1F5F9','stroke-dasharray':'3 3',visibility:'hidden','pointer-events':'none'});
  const show=t=>{
    const p=pointAt(data.points,t);
    marker.setAttribute('visibility','visible');marker.setAttribute('x1',x(t));marker.setAttribute('x2',x(t));
    cursor.textContent=timeLabel(t,true)+' · Stvarna '+fmt(p?.actual??null)+' · Zadana '+fmt(p?.target??null)+' · Ventil '+(p?.valve??'—')+' · HVAC '+(p?.action??'—');
  };
  const pointer=e=>{const bounds=svg.getBoundingClientRect();if(!bounds.width)return;const local=(e.clientX-bounds.left)*W/bounds.width;show(data.start+Math.max(0,Math.min(1,(local-left)/(right-left)))*(data.end-data.start));};
  svg.addEventListener('pointerdown',pointer);svg.addEventListener('pointermove',e=>{if(e.pointerType==='mouse'||e.buttons)pointer(e);});
  svg.setAttribute('tabindex','0');let keyboardTime=data.end;
  svg.addEventListener('keydown',e=>{if(!['ArrowLeft','ArrowRight'].includes(e.key))return;e.preventDefault();keyboardTime=Math.max(data.start,Math.min(data.end,keyboardTime+(e.key==='ArrowLeft'?-1:1)*(data.end-data.start)/24));show(keyboardTime);});
  host.append(svg);
}
