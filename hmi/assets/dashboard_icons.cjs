// Original dashboard artwork. Regenerate with Node and @resvg/resvg-js 2.6.2.
// Only the generated ARGB8888 descriptors are used by LVGL. No runtime SVG decoder.
const {Resvg}=require('@resvg/resvg-js')
const fs=require('node:fs'),path=require('node:path')
const group=(x,y,content,k=1)=>`<g transform="translate(${x} ${y}) scale(${k})">${content}</g>`
const white='#f1f6fb',card='#151f29',strip='#202c38',blue='#49bde9',gold='#efc15a',mint='#65d2a7',grey='#8192a3'
const box=(x,y,w,h,f=card,r=7,s='none')=>`<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="${r}" fill="${f}" stroke="${s}"/>`
const line=(d,c,w=2,f='none',attr='')=>`<path d="${d}" stroke="${c}" stroke-width="${w}" stroke-linejoin="round" stroke-linecap="round" fill="${f}" ${attr}/>`
const dot=(x,y,r,f,s='none',w=1)=>`<circle cx="${x}" cy="${y}" r="${r}" fill="${f}" stroke="${s}" stroke-width="${w}"/>`
const bolt=(c)=>line('M-4 -11H4L1 -3H7L-3 11L-1 2H-7Z',c,1,c)
function energyBadge(){
return line('M-3 -11H6L2 -3H9L-4 12L-1 2H-8Z','#82501b',2,'#aa6522')
 +line('M-4 -11H5L1 -3H8L-4 11L-2 1H-9Z','#ffdf81',1,'#f3bf46')
 +line('M-4 11L1 -3H8Z','none',0,'#e69728')+line('M-8 0L-3.5 -10H3','#fff4ba',1.8)
}
function waterBadge(){
const d='M0 -12C-2 -7 -9 -1 -9 3A9 9 0 0 0 9 3C9 -1 3 -6 0 -12Z'
return line(d,'#205673',2,'#2788ba')+line('M0 -11Q-8 -1 -8 3Q-7 11 1 9Q9 7 6 0Z','none',0,'#45bdeb')
 +line('M0 -11Q-8 -1 -8 3Q-8 8 -2 10','#96e2ff',1.6)+line('M-3 -3Q-6 1 -5 4','#e0f7ff',2.2)+dot(-3,6,1,'#c7eeff')
}
function cabinetBadge(){
let s=box(-11,-11,23,23,'#685eaa',3)+box(-11,-11,21,21,lilac,2.4)
s+=line('M-10 7V-9H8','#e3ddff',1.6)
for(const y of [-7,1]){
 s+=box(-8,y,15,6,'#282543',1)
 for(let x=-7;x<6;x+=5)s+=box(x,y+1,3,4,'#8879d0',.5)+box(x,y+1,3,2,'#dfdafa',.5)
}
return s+box(8,-2,2,5,'#4e4777',.5)
}
function diagnosticsBadge(){
return box(-13,-10,26,19,'#9b5b28',3)+box(-13,-10,25,17,'#eda553',3)+box(-11,-8,21,13,'#242936',1.6)
 +line('M-12 3V-7Q-12 -9 -10 -9H9','#ffda99',1.4)
 +line('M-9 0H-5L-2 -5L1 3L4 -1H8','#ffc97d',1.9)
 +box(-2,8,4,3,'#ca8344',.5)+box(-7,10,14,2,'#ffcb86',1)
}
function heatingBadge(){
let s=box(-12,-4,24,3,'#be617a',1)+box(-12,5,24,3,'#be617a',1)
for(let x=-10;x<=6;x+=5)s+=box(x,-7,4.5,17,'#ad4e68',2)+box(x,-8,3.8,16,'#f48aa0',2)+box(x,-7,1.3,12,'#ffd7de',.6)
return s+line('M-8 9v2M8 9v2','#e1829b',2)+box(10,-6,3,4,'#ffc1ce',1)
}
function vrfBadge(){
let s=dot(0,0,11,'#172d33','#499e9a',2)+line('M-11 0A11 11 0 0 1 9 -6','#a2e8de',1.6)
for(let i=0;i<3;i++)s+='<g transform="rotate('+120*i+')">'+line('M-1 -1C-7 -6 -2 -10 3 -8Q6 -6 1 0Z','#82dcd3',1,'#4eaaa5')+'</g>'
return s+dot(0,0,3,'#b1efe8','#235154',1.4)
}
function settingsBadge(){
let s=''
for(let i=0;i<8;i++)s+='<g transform="rotate('+45*i+')">'+box(-2,-11,4,6,'#9eb4c6',.8)+'</g>'
return s+dot(0,0,8.5,'#7c93a8')+dot(0,-1,7.6,'#d4e4ee')+line('M-7 0A7 7 0 0 1 4 -7',white,1.6)+dot(0,0,4.5,strip,'#597388',1.2)
}
const lilac='#b5abff'
const metal=c=>({
 [gold]:['#fff0ab','#f4c655','#a36a2b','#694621'],
 [mint]:['#b6f9dc','#6ad9b0','#318268','#1b5148'],
 [lilac]:['#e3dbff','#b4a8ff','#7364b6','#443b70'],
 [blue]:['#b7edff','#6dd4fb','#3788ac','#24506c'],
 [grey]:['#a2b2c1','#8193a5','#506273','#334251']
})[c]
const offset=(x,y,s)=>`<g transform="translate(${x} ${y})">${s}</g>`
function pv(c){
const [shine,face,deep,shade]=metal(c),idle=c===grey
let s=''
for(let i=0;i<8;i++)s+='<g transform="rotate('+45*i+' 0 -24)">'+line('M0 -37V-41',face,2.7)+'</g>'
s+=dot(0,-24,10.5,deep)+dot(0,-25,9.5,face)+line('M-7 -26Q-6 -32 0 -32',shine,2.7)
s+=box(-5,18,10,14,deep,1)+box(-4,19,3,13,face,1)+box(-18,31,36,5,deep,2)+box(-17,30,34,2,shine,1)
s+=line('M-34 20V24H34V20Z',shade,2,deep)
s+=line('M-26 -5H26L34 20H-34Z',face,3,idle?'#2a3948':'#225075')
s+=line('M-25 -3H-7L-29 17H-31ZM-3 -3H5L-17 18H-25Z','none',0,idle?'#405263':'#417e9f')
s+=line('M-13 -4L-17 19M0 -4V19M13 -4L17 19M-29 7H29',idle?face:'#a8d7e9',1.6)
return s+line('M-34 19L-26 -5H26',shine,2)+line('M-32 21H32',face,2)
}
function grid(c){
const [shine,face,deep,shade]=metal(c)
let s=''
for(const x of [-21,21]){
s+=box(x-7,31,14,6,deep,1)+box(x-7,31,14,2,shine,1)
}
const legs='M-21 31L-10 5L-3 -33H3L10 5L21 31'
const braces='M-16 21L10 5H-10L16 21H-16M-16 21L6 31M16 21L-6 31M-8 3L6 -16M8 3L-6 -16M-6 -16L3 -32M6 -16L-3 -32'
s+=offset(3,2,line(legs,shade,5)+line(braces,shade,3))
s+=line(braces,deep,3.8)+line(braces,face,1.9)+line(legs,deep,5)+offset(-1,-1,line(legs,shine,2.3))
for(const [w,y] of [[22,-17],[30,2]]){
s+=line('M-'+w+' '+y+'l'+(w-6)+' -9M'+w+' '+y+'l-'+(w-6)+' -9',face,2.5)
s+=box(-w-1,y-2,2*w+2,5,deep,1)+box(-w-1,y-2,2*w+2,2,shine,1)
for(const x of [3-w,w-3]){
s+=box(x-1.5,y+2,3,10,deep,1)+box(x-3.5,y+4,7,2,face,1)+box(x-3.5,y+8,7,2,shine,1)
}}
return s+box(-5,-36,10,4,face,1)+box(-5,-36,10,1.6,shine,1)
}
function home(c,badge=bolt){
const [shine,face,deep,shade]=metal(c)
let s=box(12,-25,8,17,deep,1)+box(11,-26,10,4,face,1)
s+=line('M-25 -5V22H25V-5L0 -25Z',face,2.5,shade)
s+=line('M-22 -3L0 -21V20H-22Z','none',0,c===grey?'#455868':'#306988')
s+=line('M-24 0L0 -19L24 0',deep,4)+line('M-32 0L0 -27L32 0',deep,6)+line('M-32 -2L0 -29L32 -2',shine,3.5)
s+=line('M-25 -4V21H25',face,2.5)+line('M-28 23H28',deep,3.5)
return s+group(0,4,badge(shine),1.1)
}
function image(name,content,width,height,scale=1,muted=false){
 const svg=`<svg xmlns="http://www.w3.org/2000/svg" width="${width}" height="${height}"><g transform="translate(${width/2} ${height/2}) scale(${scale})">${content}</g></svg>`
 const rgba=new Resvg(svg).render().pixels
 const words=[]
 for(let i=0;i<rgba.length;i+=4){
  const a=rgba[i+3]
  // resvg uses premultiplied RGBA. LVGL expects straight alpha.
  const rgb=[0,1,2].map(j=>Math.min(255,Math.round(rgba[i+j]*255/a)))
  if(muted)rgb.fill(Math.round((rgb[0]*3+rgb[1]*6+rgb[2])/10))
  const argb=((a<<24)|(rgb[0]<<16)|(rgb[1]<<8)|rgb[2])>>>0
  words.push(a?'0x'+argb.toString(16).padStart(8,'0'):'0')
 }
 const rows=[]
 for(let i=0;i<words.length;i+=width)rows.push('    '+words.slice(i,i+width).join(',')+',')
 return `static const uint32_t ${name}_pixels[] = {
${rows.join('\n')}
};
static const lv_image_dsc_t ${name} = {
    .header = {.magic=LV_IMAGE_HEADER_MAGIC, .cf=LV_COLOR_FORMAT_ARGB8888,
               .w=${width}, .h=${height}, .stride=${width*4}},
    .data_size=sizeof ${name}_pixels, .data=(const uint8_t *)${name}_pixels,
};
`
}
function save(file,content){
 const dir=path.resolve(__dirname,'../firmware/components/application')
 fs.writeFileSync(path.join(dir,file),'/* Generated by hmi/assets/dashboard_icons.cjs. */\n'+content)
}
let nav=''
for(const [name,draw] of Object.entries({energyBadge,waterBadge,heatingBadge,vrfBadge,
                                         cabinetBadge,diagnosticsBadge,settingsBadge})){
 // Ruler calibration on Rev 1.2: 448 horizontal pixels span 480 vertical
 // pixels. Rasterize at the panel aspect to keep small strokes sharp.
 const heightScale = name === 'settingsBadge' ? 0.9 : 0.84
 nav+=image(name,draw(),24,24,`${heightScale*448/480} ${heightScale}`)
}
// MQTT mark from the supplied reference. Render the negative space in white
// for contrast on the dark header. The mint dot retains the connected colour.
const mqttMark='<clipPath id="tile">'+box(-11,-11,22,22,white,2)+'</clipPath>'
 +'<g clip-path="url(#tile)">'+box(-11,-11,22,22,'#fff',2)
 +dot(-11,11,9.7,'#660066')
 +[14.9,21.8,28.7].map(r=>dot(-11,11,r,'none','#660066',3.6)).join('')+'</g>'
 +dot(9,9,3.8,mint,strip,1.5)
nav+=image('mqttBadge',mqttMark,26,28,'0.933333 1')
save('gui_framework/dashboard_icons.inc',nav)
let flow=''
for(const [name,draw,c,w,h,k] of [['panel',pv,gold,58,68,.76],['pylon',grid,mint,56,66,.82],
                                   ['home',home,blue,64,58,.91]]){
 flow+=image(name+'_art',draw(c),w,h,k)+image(name+'_muted',draw(grey),w,h,k)
}
save('energy/energy_icons.inc',flow)

const waterHome=home(blue,waterBadge)
save('water/water_home.inc',image('water_home',waterHome,64,58,.91)
 +image('water_home_closed',waterHome,64,58,.91,true))
