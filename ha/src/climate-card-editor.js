// Home Assistant adapter. Keep transient editor state across ordinary hass updates.
// Convert only validated numeric rings to a neutral floor plan. Source markup,
// references, paint attributes and document metadata never reach the canvas.
async function rasterPlan(file){
  const parsed=globalThis.SmartHomeClimateSvgImport.parse(await file.text());
  if(parsed.errors.length)throw Error('Unsupported artwork');
  const {width,height}=parsed.view;
  const canvas=document.createElement('canvas'),scale=2048/Math.max(width,height);
  canvas.width=Math.round(width*scale);
  canvas.height=Math.round(height*scale);
  if(!canvas.width||!canvas.height)throw Error('Invalid proportions');
  const ctx=canvas.getContext('2d');
  ctx.fillStyle='#324457';
  ctx.strokeStyle='#b9ccdc';
  ctx.lineWidth=2;
  for(const region of Object.values(parsed.regions)){
    ctx.beginPath();
    for(const ring of region.rings){
      ring.forEach(([x,y],i)=>i?ctx.lineTo(x*canvas.width,y*canvas.height):ctx.moveTo(x*canvas.width,y*canvas.height));
      ctx.closePath();
    }
    ctx.fill('evenodd');
    ctx.stroke();
  }
  const blob=await new Promise(resolve=>canvas.toBlob(resolve,'image/png'));
  if(!blob||globalThis.SmartHomeClimateEditorDom.checkImageFile(blob))throw Error('Invalid PNG');
  return blob;
}

class ClimateCardEditor extends HTMLElement {
  constructor(){
    super();
    this.attachShadow({mode:'open'});
  }
  setConfig(config){
    this.config=config;
    this.geometryKey=JSON.stringify(config.geometry??null);
    this.mount();
  }
  set hass(value){
    const unchanged=this.home&&value&&this.home.floors===value.floors&&this.home.areas===value.areas;
    this.home=value;
    if(unchanged)return;
    this.mount();
  }
  mount(){
    if(!this.home||!this.config)return;
    const registry=geometryRegistry(discoverLayout(this.home)),signature=JSON.stringify(registry);
    const key=this.geometryKey;
    const message=text=>{this.key=null;this.host=null;this.shadowRoot.textContent=text;};
    if(own(this.config,'layout_version')&&this.config.layout_version!==2)return message('Unsupported layout. Use YAML.');
    if(!registryMode(this.config))return message('Legacy layout retained. Use YAML or migrate to layout version 2.');
    if(this.key===key){
      if(this.signature!==signature)this.panel.dispatch({type:'registry',zonesBySurface:registry});
      this.signature=signature;
      return;
    }
    const geometry=this.config.geometry;
    if(geometry!=null&&(!mapping(geometry)||geometry.geometry_version!==1||
       (own(geometry,'surfaces')&&!mapping(geometry.surfaces))))
      return message('Unsupported or invalid geometry. Check YAML before editing.');
    this.signature=signature;
    const style=document.createElement('style');
    style.textContent=`
      :host{display:block;color:var(--primary-text-color)}
      section{display:grid;gap:10px;grid-template-columns:minmax(0,1fr)}
      button,select,input{font:inherit;min-height:40px;max-width:100%;box-sizing:border-box}
      input[type=checkbox]{vertical-align:middle}
      .regions{padding:0;list-style:none;display:flex;flex-wrap:wrap;gap:6px}
      .toolbar{display:flex;flex-wrap:wrap;gap:8px}button[aria-pressed=true]{outline:2px solid var(--primary-color)}
      .stage{position:relative;overflow:hidden}.stage svg{width:100%;height:100%;position:absolute;inset:0}
      [data-ok=false]{color:var(--error-color)}`;
    const allow=document.createElement('input');
    allow.setAttribute('type','checkbox');
    allow.setAttribute('aria-label','Allow image upload');
    const warning=document.createElement('label');
    warning.textContent='Allow image upload. Anyone with the image URL can view it. Uploaded files remain even if you cancel. ';
    warning.append(allow);
    const host=document.createElement('section');
    this.shadowRoot.replaceChildren(style,warning,host);
    this.key=key;
    this.host=host;
    const adapter=globalThis.SmartHomeClimateEditorDom;
    this.panel=adapter.create({document,root:host,stored:this.config.geometry,zonesBySurface:registry,
      allowSvgPlan:true,
      uploadImage:async file=>{
        if(!allow.checked || this.host!==host)throw Error('Upload disabled');
        if(file.type==='image/svg+xml')file=await rasterPlan(file);
        const bitmap=await createImageBitmap(file);
        const {width,height}=bitmap;
        bitmap.close();
        if(!width||!height||width>16384||height>16384||this.host!==host||!allow.checked)
          throw Error('Invalid image');
        const body=new FormData();
        body.append('file',file,'plan.'+(file.type==='image/jpeg'?'jpg':file.type==='image/webp'?'webp':'png'));
        const response=await this.home.fetchWithAuth('/api/image/upload',{method:'POST',body});
        if(response.status!==200)throw Error('Upload failed');
        const {id}=await response.json();
        if(!registryId(id))throw Error('Invalid image identifier');
        return {ref:'/api/image/serve/'+id+'/original',width,height};
      },
      save:stored=>{
        if(this.host!==host)throw Error('Editor replaced');
        const detail=adapter.configChanged(this.config,stored);
        this.dispatchEvent(new CustomEvent('config-changed',{detail,bubbles:true,composed:true}));
      }
    });
  }
}
if(!customElements.get('smarthome-climate-editor'))customElements.define('smarthome-climate-editor',ClimateCardEditor);
