// Climate Lab editor DOM layer (#32, #33): draws the panel model and turns user actions into panel intents.
// Everything environment-specific is injected: the document, file reading, image upload and saving. Nothing here
// touches Home Assistant, the network or innerHTML; text is only ever set with textContent and attributes with
// setAttribute, and the preview is made of generated numeric paths (see climate-editor-panel.js).
(function(root){
'use strict';
const Panel=(typeof module==='object'&&module.exports)?require('./climate-editor-panel.js'):root.SmartHomeClimateEditorPanel;
const G=(typeof module==='object'&&module.exports)?require('./climate-geometry.js'):root.SmartHomeClimateGeometry;
const E=(typeof module==='object'&&module.exports)?require('./climate-editor.js'):root.SmartHomeClimateEditor;
const SVGNS='http://www.w3.org/2000/svg';
const IMAGE_TYPES=['image/png','image/jpeg','image/webp'];
const MAX_IMAGE_BYTES=10*1024*1024,MAX_SVG_BYTES=1024*1024;
const FILL={selected:'#f59e0b',highlighted:'#38bdf8',bound:'#3b82f6',unbound:'#94a3b8'};
const DEFAULT_ALIGN={zoom:1,pan_x:0.5,pan_y:0.5};

// Client-side gate before a file is read or uploaded; the reducer validates the result again.
function checkImageFile(file){
 if(!file||typeof file!=='object')return 'No file chosen.';
 if(!IMAGE_TYPES.includes(file.type))return 'Choose a PNG, JPEG or WebP image.';
 if(!(file.size>0)||file.size>MAX_IMAGE_BYTES)return 'The image must be between 1 byte and 10 MiB.';
 return null;
}
function checkSvgFile(file){
 if(!file||typeof file!=='object')return 'No file chosen.';
 if(!(file.size>0)||file.size>MAX_SVG_BYTES)return 'The SVG file must be between 1 byte and 1 MiB.';
 return null;
}
// The event detail a Home Assistant card editor fires to store the geometry in the card configuration.
const configChanged=(config,stored)=>({config:{...(config&&typeof config==='object'?config:{}),geometry:stored}});

function create(options){
 const doc=options.document,host=options.root;
 const readText=options.readText||(file=>file.text());
 const uploadImage=options.uploadImage,save=options.save;
 let model=Panel.create(options.stored,options.zonesBySurface);
 let draft=null,busy=false,epoch=0,previewHost=null;

 const el=(tag,attrs,text)=>{
  const n=doc.createElement(tag);
  for(const [k,v] of Object.entries(attrs||{}))n.setAttribute(k,String(v));
  if(text!==undefined)n.textContent=String(text);
  return n;
 };
 const svgEl=(tag,attrs)=>{const n=doc.createElementNS(SVGNS,tag);for(const [k,v] of Object.entries(attrs||{}))n.setAttribute(k,String(v));return n;};
 const note=(text,ok)=>{model={...model,status:{ok:!!ok,code:ok?null:'host',text,details:[]}};};
 const run=intent=>{epoch++;draft=null;model=Panel.dispatch(model,intent);render();};
 const button=(label,enabled,onClick,attrs)=>{
  const b=el('button',{type:'button',...attrs},label);b.disabled=!enabled||busy;b.addEventListener('click',onClick);return b;
 };

 function currentPlacement(view){
  if(!draft||!view.alignment)return view.background;
  const image=E.toGeometry(model.state).surfaces[view.surface].image;
  const p=image&&G.imagePlacement(image,{...view.alignment,...draft});
  return p?{ref:image.ref,left:p.left,top:p.top,width:p.width,height:p.height}:null;
 }
 // The overlay preview: same placement helper and the same normalized paths as the runtime card.
 function drawPreview(view){
  const stage=el('div',{class:'stage',role:'img','aria-label':'Mask preview'});
  stage.style.aspectRatio=String(view.alignment?view.alignment.aspect_ratio:1);
  const svg=svgEl('svg',{viewBox:Panel.VIEWBOX,preserveAspectRatio:'none'});
  const bg=currentPlacement(view);
  if(bg)svg.append(svgEl('image',{href:bg.ref,x:bg.left,y:bg.top,width:bg.width,height:bg.height,preserveAspectRatio:'none'}));
  for(const p of Panel.previewPaths(model)){
   const path=svgEl('path',{d:p.d,'fill-rule':p.fillRule,'fill-opacity':p.opacity,fill:FILL[p.state],stroke:p.selected?FILL.selected:'none','data-region':p.id,'data-state':p.state});
   path.addEventListener('click',()=>{
    if(!busy)run({type:'select_region',region:p.id});
   });
   svg.append(path);
  }
  stage.append(svg);
  return stage;
 }
 function repaintPreview(){
  if(!previewHost)return;
  previewHost.replaceChildren(drawPreview(Panel.view(model)));
 }

 async function chooseFile(input,checker,handle){
  const file=input.files&&input.files[0];
  if(!file)return;
  const problem=checker(file);
  if(problem){note(problem,false);render();return;}
  const mine=++epoch,surface=model.ui.surface;
  busy=true;note('Working…',true);render();
  try{
   const result=await handle(file);
   if(mine!==epoch||surface!==model.ui.surface){busy=false;render();return;}   // the user moved on: drop the answer
   busy=false;
   result();
  }catch(e){
   busy=false;
   if(mine===epoch)note('The file could not be used. Nothing was changed.',false);
   render();
  }
 }

 function render(){
  const view=Panel.view(model);
  const nodes=[];
  const surfaceSelect=el('select',{'aria-label':'Floor or overview'});
  surfaceSelect.append(el('option',{value:''},'Choose…'));
  for(const s of view.surfaces)surfaceSelect.append(el('option',{value:s.id},s.id+' ('+s.regions+')'));
  surfaceSelect.value=view.surface||'';surfaceSelect.disabled=busy;
  surfaceSelect.addEventListener('change',()=>run(surfaceSelect.value?{type:'select_surface',surface:surfaceSelect.value}:{type:'clear_selection'}));
  nodes.push(surfaceSelect);

  const status=el('p',{role:'status','data-ok':view.status.ok},view.status.text);
  nodes.push(status);
  if(view.status.details.length){const ul=el('ul',{class:'problems'});for(const d of view.status.details)ul.append(el('li',{'data-code':d.code},d.text));nodes.push(ul);}

  const bar=el('div',{class:'toolbar'});
  bar.append(button('Undo',view.can.undo,()=>run({type:'undo'}),{'aria-label':'Undo'}),
   button('Redo',view.can.redo,()=>run({type:'redo'}),{'aria-label':'Redo'}),
   button('Save',view.can.save,doSave,{'aria-label':'Save'}));
  nodes.push(bar);

  const svgInput=el('input',{type:'file',accept:'.svg,image/svg+xml','aria-label':'Import SVG masks'});
  svgInput.disabled=!view.can.import||busy;
  svgInput.addEventListener('change',()=>chooseFile(svgInput,checkSvgFile,async file=>{const svg=await readText(file);return()=>run({type:'import_svg',svg});}));
  nodes.push(svgInput);
  const imgInput=el('input',{type:'file',accept:IMAGE_TYPES.join(','),'aria-label':'Background image'});
  imgInput.disabled=!view.can.import||busy||typeof uploadImage!=='function';
  imgInput.addEventListener('change',()=>chooseFile(imgInput,checkImageFile,async file=>{const image=await uploadImage(file);return()=>run({type:'set_image',image});}));
  nodes.push(imgInput);

  const list=el('ul',{class:'regions','aria-label':'Regions'});
  for(const r of view.rows){
   const li=el('li');
   const b=el('button',{type:'button','aria-pressed':r.selected,'data-region':r.id},r.label);
   b.disabled=busy;
   b.addEventListener('click',()=>run({type:'select_region',region:r.id}));
   b.addEventListener('mouseenter',()=>{model=Panel.dispatch(model,{type:'hover_region',region:r.id});repaintPreview();});
   b.addEventListener('mouseleave',()=>{model=Panel.dispatch(model,{type:'hover_region',region:null});repaintPreview();});
   li.append(b);list.append(li);
  }
  nodes.push(list);
  if(view.orphans.length)nodes.push(el('p',{class:'orphans'},'Kept bindings without a region: '+view.orphans.map(o=>o.region+' → '+o.target).join(', ')));

  const target=el('select',{'aria-label':'Bind selected region to'});
  target.append(el('option',{value:''},'Choose target…'));
  for(const t of view.targets)target.append(el('option',{value:t.id},t.id+(t.uses?' ('+t.uses+')':'')));
  const sel=view.rows.find(r=>r.selected);
  target.value=sel&&sel.target?sel.target:'';target.disabled=!view.can.assign||busy;
  target.addEventListener('change',()=>{if(target.value)run({type:'assign',target:target.value});});
  nodes.push(target,
   button('Unbind',view.can.unassign,()=>run({type:'unassign'}),{'aria-label':'Unbind region'}),
   button('Remove region',view.can.remove,()=>run({type:'remove_region'}),{'aria-label':'Remove region'}));

  const al=view.alignment||{...DEFAULT_ALIGN,aspect_ratio:1};
  const slider=(name,label,min,max,step,value)=>{
   const i=el('input',{type:'range',min,max,step,'aria-label':label,'data-field':name});
   i.value=String(value);i.disabled=!view.can.align||busy;
   i.addEventListener('input',()=>{draft={...(draft||{}),[name]:Number(i.value)};repaintPreview();});
   i.addEventListener('change',()=>{
    const next={zoom:al.zoom,pan_x:al.pan_x,pan_y:al.pan_y,...(draft||{}),[name]:Number(i.value)};
    run({type:'set_alignment',...next});
   });
   return i;
  };
  nodes.push(slider('zoom','Zoom',1,8,0.05,al.zoom),slider('pan_x','Pan horizontally',0,1,0.01,al.pan_x),slider('pan_y','Pan vertically',0,1,0.01,al.pan_y),
   button('Center and reset zoom',view.can.align,()=>run({type:'set_alignment',...DEFAULT_ALIGN}),{'aria-label':'Reset alignment'}));

  previewHost=el('div',{class:'preview'});
  previewHost.append(drawPreview(view));
  nodes.push(previewHost);
  host.replaceChildren(...nodes);
 }

 async function doSave(){
  if(busy||typeof save!=='function')return;
  const mine=++epoch;busy=true;note('Saving…',true);render();
  try{
   await save(E.toStored(model.state));
   busy=false;
   if(mine===epoch)model=Panel.dispatch(model,{type:'mark_saved'});
  }catch(e){busy=false;note('Saving failed. Your edits are still here.',false);}
  render();
 }

 render();
 return {render,dispatch:run,model:()=>model,view:()=>Panel.view(model),stored:()=>Panel.toStored(model)};
}

const api={create,checkImageFile,checkSvgFile,configChanged,IMAGE_TYPES,MAX_IMAGE_BYTES,MAX_SVG_BYTES};
if(typeof module==='object'&&module.exports)module.exports=api;else root.SmartHomeClimateEditorDom=api;
})(typeof globalThis!=='undefined'?globalThis:this);
