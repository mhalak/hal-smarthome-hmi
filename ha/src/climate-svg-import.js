// Climate Lab: strict import of region masks from an SVG file (#131). Pure text-in, numbers-out: the file is never parsed
// by a DOM parser, never injected as markup and never executed. Only absolute M/L/H/V/Z paths are understood; everything
// else is rejected with a specific code and the whole file is refused (the caller keeps its existing configuration).
(function(root){
'use strict';
const VERSION=1;
const LIMITS={bytes:1048576,regions:256,rings:64,ringVertices:2048,vertices:20000,errors:20};
const ID=/^[A-Za-z][A-Za-z0-9_.:-]{0,63}$/;
const ELEMENTS=new Set(['svg','g','path','title','desc']);
const NUM=/\s*,?\s*(-?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?)/y;
const CMD=/\s*([A-Za-z])/y;
const ARGS={M:2,L:2,H:1,V:1,Z:0};
const EPS=1e-6;
const short=s=>String(s).replace(/[^A-Za-z0-9:_-]/g,'').slice(0,20);
function fail(errors,code,element,detail){if(errors.length<LIMITS.errors)errors.push({code,element:element===undefined?null:element,detail:detail===undefined?null:short(detail)});}
function viewBoxOf(value){
 if(typeof value!=='string')return null;
 const parts=value.trim().split(/[\s,]+/);
 if(parts.length!==4||!parts.every(p=>/^-?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/.test(p)))return null;
 const [x,y,w,h]=parts.map(Number);
 return [x,y,w,h].every(Number.isFinite)&&w>0&&h>0?{x,y,w,h}:null;
}
function collinear(ring){
 const a=ring[0];let b=null;
 for(const p of ring){if(p[0]!==a[0]||p[1]!==a[1]){b=p;break;}}
 if(!b)return true;
 for(const p of ring){if((b[0]-a[0])*(p[1]-a[1])-(b[1]-a[1])*(p[0]-a[0])!==0)return false;}
 return true;
}
// Returns {rings} or {code, detail}.
function pathRings(d,vb){
 if(typeof d!=='string'||!d.trim())return {code:'malformed_path'};
 const rings=[];let ring=null,cur=null,start=null,i=0,total=0,closed=false;
 const finish=()=>{
  if(!ring)return null;
  const pts=[];for(const p of ring){const l=pts[pts.length-1];if(!l||l[0]!==p[0]||l[1]!==p[1])pts.push(p);}
  if(pts.length>1&&pts[0][0]===pts[pts.length-1][0]&&pts[0][1]===pts[pts.length-1][1])pts.pop();
  ring=null;
  if(pts.length>LIMITS.ringVertices)return {code:'too_many_vertices'};
  if(pts.length<3||collinear(pts))return {code:'degenerate_ring'};
  if(rings.length>=LIMITS.rings)return {code:'too_many_rings'};
  total+=pts.length;rings.push(pts);return null;
 };
 const num=()=>{NUM.lastIndex=i;const m=NUM.exec(d);if(!m)return null;i=NUM.lastIndex;const v=Number(m[1]);return Number.isFinite(v)?v:undefined;};
 while(true){
  CMD.lastIndex=i;const m=CMD.exec(d);
  if(!m)break;
  i=CMD.lastIndex;let c=m[1];
  if(!Object.prototype.hasOwnProperty.call(ARGS,c))return {code:'unsupported_command',detail:c};
  if(c==='Z'){
   if(!ring&&!closed)return {code:'malformed_path'};
   const e=finish();if(e)return e;closed=true;cur=start;continue;
  }
  if(c!=='M'&&(!cur||closed))return {code:'malformed_path'};
  let first=true;
  while(true){
   const save=i,args=[];let bad=false;
   for(let k=0;k<ARGS[c];k++){const v=num();if(v===null){bad=true;break;}if(v===undefined)return {code:'malformed_path'};args.push(v);}
   if(bad){if(first||i!==save)return {code:'malformed_path'};i=save;break;}
   first=false;
   if(c==='M'){const e=finish();if(e)return e;cur=[args[0],args[1]];start=cur;ring=[cur];closed=false;c='L';}
   else{
    cur=c==='L'?[args[0],args[1]]:c==='H'?[args[0],cur[1]]:[cur[0],args[0]];
    ring.push(cur);
   }
   if(ring&&ring.length>LIMITS.ringVertices*2)return {code:'too_many_vertices'};
  }
 }
 if(/\S/.test(d.slice(i)))return {code:'malformed_path'};
 const e=finish();if(e)return e;
 if(!rings.length)return {code:'malformed_path'};
 const out=[];
 for(const r of rings){
  const n=[];
  for(const p of r){
   const x=(p[0]-vb.x)/vb.w,y=(p[1]-vb.y)/vb.h;
   if(!(x>=-EPS&&x<=1+EPS&&y>=-EPS&&y<=1+EPS))return {code:'out_of_view'};
   n.push([Math.min(1,Math.max(0,x)),Math.min(1,Math.max(0,y))]);
  }
  out.push(n);
 }
 return {rings:out,vertices:total};
}
function parse(text){
 const errors=[],result={svg_import_version:VERSION,view:null,regions:{},errors};
 const reject=()=>{result.regions={};return result;};
 if(typeof text!=='string'){fail(errors,'not_svg');return reject();}
 if(text.length>LIMITS.bytes){fail(errors,'too_large');return reject();}
 if(/<!(?:DOCTYPE|ENTITY)/i.test(text)){fail(errors,'unsupported_doctype');return reject();}
 if(/<!--|<!\[CDATA\[|<\?(?!xml\s)/i.test(text)){fail(errors,'unsupported_markup');return reject();}
 const body=text.replace(/^\s*<\?xml\s[^<>]*\?>/i,'');
 const TAG=/<(\/?)([A-Za-z][\w:.-]*)((?:"[^"<>]*"|'[^'<>]*'|[^<>"'])*)>/g;
 let m,last=0,index=0,seenSvg=false,vb=null,depthSvg=0,total=0,regions=0,leftover='';
 const ids=new Set();
 while((m=TAG.exec(body))){
  leftover+=body.slice(last,m.index);last=TAG.lastIndex;
  const closing=m[1]==='/',name=m[2].toLowerCase(),attrs=m[3];
  const el=index++;
  if(!ELEMENTS.has(name)){fail(errors,'unsupported_element',el,name);continue;}
  if(!seenSvg&&(name!=='svg'||closing)){fail(errors,'not_svg',el);return reject();}
  if(closing){if(name==='svg')depthSvg--;continue;}
  const selfClose=/\/\s*$/.test(attrs);
  const a=Object.create(null);
  const AT=/([^\s=\/"'<>]+)(?:\s*=\s*(?:"([^"]*)"|'([^']*)'))?/g;let t;
  while((t=AT.exec(attrs))){
   const k=t[1].toLowerCase(),v=t[2]!==undefined?t[2]:(t[3]!==undefined?t[3]:'');
   if(k==='transform'||k==='gradienttransform'||k==='patterntransform'){fail(errors,'unsupported_transform',el);continue;}
   if(/^on/.test(k)||k==='href'||/:href$/.test(k)||k==='style'||/javascript:/i.test(v)){fail(errors,'unsupported_attribute',el,k);continue;}
   a[k]=v;
  }
  if(name==='svg'){
   if(seenSvg){fail(errors,'unsupported_element',el,'svg');continue;}
   seenSvg=true;if(!selfClose)depthSvg++;
   vb=viewBoxOf(a.viewbox);
   if(!vb){fail(errors,'invalid_viewbox',el);}else result.view={width:vb.w,height:vb.h};
   continue;
  }
  if(name!=='path')continue;
  if(!vb)continue;
  if(depthSvg<1){fail(errors,'not_svg',el);continue;}
  const id=a.id;
  if(id===undefined||id===''){fail(errors,'missing_id',el);continue;}
  if(!ID.test(id)||id in Object.prototype){fail(errors,'invalid_id',el);continue;}
  if(ids.has(id)){fail(errors,'duplicate_id',el);continue;}
  ids.add(id);
  if(a['fill-rule']==='nonzero'||a['clip-rule']==='nonzero'){fail(errors,'unsupported_fill_rule',el);continue;}
  if(++regions>LIMITS.regions){fail(errors,'too_many_regions',el);return reject();}
  const r=pathRings(a.d,vb);
  if(r.code){fail(errors,r.code,el,r.detail);continue;}
  total+=r.vertices;
  if(total>LIMITS.vertices){fail(errors,'too_many_vertices',el);return reject();}
  result.regions[id]={fill_rule:'evenodd',rings:r.rings};
 }
 leftover+=body.slice(last);
 if(leftover.includes('<'))fail(errors,'malformed_markup');
 if(!seenSvg)fail(errors,'not_svg');
 else if(!errors.length&&!Object.keys(result.regions).length)fail(errors,'no_regions');
 return errors.length?reject():result;
}
function aspectMatches(result,image){
 if(!result||!result.view||!image||!(image.width>0)||!(image.height>0))return false;
 const a=result.view.width/result.view.height,b=image.width/image.height;
 return Math.abs(a-b)/b<=0.01;
}
const api={VERSION,LIMITS,parse,aspectMatches};
if(typeof module==='object'&&module.exports)module.exports=api;else root.SmartHomeClimateSvgImport=api;
})(typeof globalThis!=='undefined'?globalThis:this);
