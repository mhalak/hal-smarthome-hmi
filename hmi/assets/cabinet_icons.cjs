// Regenerate with Node and sharp. The panel uses LVGL's native ARGB8888 images.
const fs=require('node:fs'),path=require('node:path'),sharp=require('sharp');
// Cabinet pictograms. The geometry is shared by the diagram and search list.
const white='#eff6fc', cyan='#49bde9', mint='#65d2a7', yellow='#efc15a', lilac='#b5abff', pale='#a9bccb', rim='#344251', ink='#151e28';
function svg(content,w=80,h=80,view='-40 -40 80 80'){
  return '<svg aria-hidden="true" width="'+w+'" height="'+h+'" viewBox="'+view+'" xmlns="http://www.w3.org/2000/svg" fill="none" stroke-linecap="round" stroke-linejoin="round">'+content+'</svg>';
}
const r=(x,y,w,h,fill,rx=2,s='none',sw=1)=>'<rect x="'+x+'" y="'+y+'" width="'+w+'" height="'+h+'" rx="'+rx+'" fill="'+fill+'" stroke="'+s+'" stroke-width="'+sw+'"/>';
const d=(x,y,rad,fill,s='none',sw=1)=>'<circle cx="'+x+'" cy="'+y+'" r="'+rad+'" fill="'+fill+'" stroke="'+s+'" stroke-width="'+sw+'"/>';
const p=(path,stroke=white,sw=2,fill='none',attrs='')=>'<path d="'+path+'" stroke="'+stroke+'" stroke-width="'+sw+'" fill="'+fill+'" '+attrs+'/>';
const g=(x,y,s,k=1)=>'<g transform="translate('+x+' '+y+') scale('+k+')">'+s+'</g>';
const txt=(x,y,str,color,size,weight=650)=>'<text x="'+x+'" y="'+y+'" text-anchor="middle" fill="'+color+'" font-family="Roboto, sans-serif" font-size="'+size+'" font-weight="'+weight+'">'+str+'</text>';
const metal={
  silver:['#e9f4fc','#aec5d7','#688298','#394d60','#222f3e'],
  sky:['#c1f0ff','#6ed2f7','#348bb1','#24516a','#112c40'],
  iris:['#e3dbff','#b5abff','#786ec2','#474376','#2b2949'],
  amber:['#fff1c1','#f4c655','#b97929','#694621','#3b3124']
};
function screw(x,y,pal){
  const [hi,f,side,shade,base]=pal;
  return g(x,y,d(0,.6,3.8,shade)+d(0,0,2.9,f)+p('M-1.6 1.6L1.6 -1.6',base,1.3)+p('M-2.2 -.8Q-1.8 -2.5 0 -2.6',hi,1));
}
function moduleCase(width,pal,n){
  const [hi,f,side,shade,base]=pal, a=width/2;
  let art=r(-a-2,-30,width+4,62,shade,5)+r(-a+1,-36,width-2,72,side,4)+r(-a,-36,width-2,69,f,4);
  art+=p('M'+(-a+2)+' -26v-6q0 -2 2 -2h'+(width-9),hi,2);
  for(let i=0;i<n;i++){
    const x=(i+.5)*(width-3)/n-a;
    art+=screw(x,-29,pal)+screw(x,27.5,pal);
  }
  art+=r(-a-1,-23,width+2,46,shade,3)+r(-a-1,-24,width,44,f,3)+r(-a+1,-22,width-4,40,base,2);
  art+=p('M'+(-a)+' 15v-36q0 -2 2 -2h'+(width-5),hi,1.7);
  return art;
}
function phase(triple=false){
  const [hi,f,side,shade,base]=metal.amber;
  let art=d(0,1,29,shade)+d(0,0,26,base,f,3.2)+p('M-25 0A25 25 0 0 1 11 -22.5',hi,2);
  art+=p('M-4 -17H8L2 -5H13L-7 18L-3 3H-13Z',side,2.2,side);
  art+=p('M-5 -18H7L1 -5H12L-7 17L-3 2H-14Z',f,1,f)+p('M-12 0L-4.5 -17H4',hi,2)+p('M-7 17L1 -5H12Z','none',0,'#e69728');
  if(triple)art+=d(-17,24,3,'#f08a5d')+d(0,29,3,'#e77fb3')+d(17,24,3,'#b8d86b');
  return art;
}
function protection(double){
  const w=double?52:32, a=w/2, pal=metal.silver;
  let art=moduleCase(w,pal,double?2:1);
  art+=r(-a+4,-19,w-10,7,'#405669',1.3);
  if(double)art+=r(-a+5,-18,11,11,yellow,2)+txt(-a+10.5,-9.6,'T','#493821',10,800)+p('M-4 -15H16',pale,2.5);
  else art+=p('M-9 -15H6',pale,2.5);
  const x=double?4:-1,b=double?14:10;
  art+=g(x,2,r(-b+3,-11,b*2-6,23,'#0e1821',2)+r(-b+5,-8,b*2-10,19,'#577288',1)+r(-b,-6,b*2,15,'#152130',2)+r(-b,-7,b*2,11,'#839fb4',2)+r(-b,-7,b*2,6,'#cfdeeb',1.8)+p('M'+(-b+2)+' -6h'+(b*2-4),'#f4fcff',1.6));
  if(double)art+=p('M-18 2v10M-14 2v10','#617c91',1.6);
  return art;
}
function meterPic(ct=false){
  let a=moduleCase(52,metal.sky,3);
  a+=r(-21,-18,40,19,'#9bdef0',2)+r(-19.5,-16.5,37,16,'#c7eff6',1)+txt(-1,-4,ct?'CT':'kWh','#18394e',14,750);
  a+=d(-16,9,2.6,cyan)+r(-9,6,9,6,'#4e93b1',1)+r(4,6,11,6,'#4e93b1',1)+p('M-7 7h5M6 7h7','#94daf4',1.3);
  return a;
}
function relayPic(known){
  let a=moduleCase(40,metal.iris,2);
  a+=r(-16,-19,30,7,'#484878',1.5)+d(-10,-15.5,2.4,known?mint:pale)+p('M-3 -15.5H9','#aba4df',2);
  a+=p('M-11 0H-7M6 0H10M-6 0L4 -6M-1 -2V5','#d8d3ff',1.8)+d(-7,0,1.8,lilac)+d(6,0,1.8,lilac)+r(-10,6,18,6,'none',1,'#c3baff',1.6)+p('M-8 11L5 7','#d8d3ff',1.5);
  return a;
}
function socket(){
  return r(-30,-30,60,60,'#4e647b',6)+r(-31,-32,59,58,pale,6)+d(-1,-3,23,'#344757','#e7f2fe',2)+d(-10,-3,4,'#0b1118')+d(8,-3,4,'#0b1118')+p('M-1 -25V-18M-1 19V12',white,3);
}
function modulePic(input=false){
 const pal=input?metal.sky:metal.iris;
 let a=moduleCase(57,pal,4);
 for(const y of [-12,7])for(let x=-18;x<=18;x+=9)a+=r(x-3,y-3,6,6,pal[1],1)+p('M'+(x-2)+' '+(y-2)+'h4',pal[0],1);
 return a+p('M-16 -3H-4M2 -3H15',pal[2],3);
}
function windowPic(blind=false){
 const [hi,f,side,shade,base]=metal.sky;
 let a=r(-30,-31,62,64,shade,4)+r(-30,-32,59,61,base,3,f,3)+p('M-30 27V-32H28',hi,2);
 if(blind){for(let y=-26;y<9;y+=8)a+=r(-26,y,52,6,side,1)+p('M-25 '+y+'h50',f,1.8)}
 else a+=p('M0 27V-30M-25 -5H24',f,3)+p('M-21 -12L-11 -22M-21 -21l3 -3M8 15L18 5',side,3);
 return a+r(-35,28,69,6,side,2)+r(-35,28,69,2,hi,1);
}
function bulb(){
 return p('M-11 13C-11 4 -23 1 -23 -12A23 23 0 0 1 23 -12C23 1 11 4 11 13Z','#efc15a',3,'#493a25')+p('M-15 -15Q-14 -24 -5 -26','#fff0ab',3)+p('M-3 13V0L-10 -7M3 13V0L10 -7','#f4c655',2.4)+r(-12,16,24,13,'#8193a5',4)+p('M-10 18H10M-10 24H10M-5 32H5','#d8e4ef',3);
}
function valve(){
 return r(-36,-3,72,17,'#305773',3,'#87d2f3',2)+r(-4,-24,8,26,'#5394b4')+r(-26,-30,52,9,'#73cee8',4)+r(-23,-10,46,34,'#1c344b',5,'#8bd6ef',3)+p('M-16 -3L16 17V-3L-16 17Z','#b7edff',3);
}
function socketSymbol(){return r(-27,-27,54,54,'#2d4053',5,pale,3)+r(-15,-16,30,32,'#172431',3,pale,2)+p('M-10 3V-10H10V3Z',pale,2,pale)}

const shapes={
  PHASE:phase(), RCD:protection(true), BREAKER:protection(false), METER:meterPic(),
  RELAY:relayPic(false), INPUT:modulePic(true), OUTPUT:modulePic(false),
  WINDOW:windowPic(), BLIND:windowPic(true), LIGHT:bulb(),
  PUMP:d(0,0,29,'#253f51',cyan,3)+p('M-11 -16L16 0L-11 16Z',cyan,3,'#477b93'),
  SOCKET:socket(), VALVE:valve(), GENERIC:socketSymbol(),
  SPARE:p('M-22 0H22',pale,4)+d(0,0,31,'none',pale,3),
  UNKNOWN:d(0,0,25,'#222e3b',pale,2)+txt(0,10,'?',pale,30)
};

// The trace ends at the lower left of the relay. IDs are LVGL labels.
function controller(){
  const wire='M162 0 V4 C162 15 150 14 147 24 Q145 30 139 30 H131';
  let art=p(wire,'#271f48',6)+p(wire,'#9b86ef',4)+p(wire,'#d7cffe',1.25);
  art+=r(3,12,129,38,'#0e352f',4)+r(5,11,127,36,'#154b46',4,'#56ab94',1.2);
  art+=p('M119 14H64l-4 4H48l-4 -4H15M117 44H59l-4 -4H34l-4 4H7','#348976',1.15);
  art+=p('M30 22H22l-6 -5H5M29 26H19l-5 -5H4M30 37H25l-4 4H4M30 32H8','#5bb49b',1.45);
  art+=r(1,22,18,14,'#10272b',1,'#57787a',1);
  for(let i=0;i<4;i++) art+=r(15-i*4,19,1.8,3,'#dac588')+r(15-i*4,36,1.8,3,'#dac588');
  art+=p('M3 11v36','#86bdb2',1.5,'none','stroke-dasharray="3 4"');
  art+=d(25,18,1.7,'#bd9863')+d(25,38,1.7,'#c7ab66');
  // Solder pads and socket for the LVGL output lamp at (103,29).
  art+=p('M103 14V44','#5bb49b',1.5);
  art+=r(100,19,6,4,'#d0bc83',1)+r(100,35,6,4,'#d0bc83',1);
  art+=d(103,29,7,'#091f22','#44867c',1);
  art+=r(112,15,25,30,'#10292d',4)+r(113,15,24,27,'#298064',3,'#8bdcc5',1.3);
  art+=r(114,16,22,3,'#a3ebcd')+r(115,37,20,3,'#16594a');
  art+=g(125,29,screw(0,0,metal.silver),2.02)+r(137,26,6,8,'#dcac5c',1)+r(137,27,5,2,'#ffecb6');
  return art+r(27,17,34,24,'#0d3534',3,'#79ba9f',1);
}

async function write(){
  const target=path.resolve(__dirname,'../firmware/components/application/cabinet/cabinet_icons.inc');
  const code=['/* Generated by hmi/assets/cabinet_icons.cjs. */'];
  const size=68;
  async function pixelsFor(name,source){
    const raw=await sharp(Buffer.from(source)).ensureAlpha().raw().toBuffer();
    const pixels=[];
    for(let i=0;i<raw.length;i+=4)pixels.push(raw[i+2],raw[i+1],raw[i],raw[i+3]);
    code.push('static const uint8_t art_'+name+'[] __attribute__((aligned(4))) = {');
    for(let i=0;i<pixels.length;i+=32)code.push('    '+pixels.slice(i,i+32).join(',')+',');
    code.push('};');
  }
  for(const [name,shape] of Object.entries(shapes))await pixelsFor(name,svg(shape,size,size));
  code.push('static const lv_image_dsc_t icons[] = {');
  for(const name of Object.keys(shapes))code.push('    [CI_'+name+']={.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_ARGB8888,.w='+size+',.h='+size+',.stride='+size*4+'},.data_size=sizeof art_'+name+',.data=art_'+name+'},');
  code.push('};','');
  fs.writeFileSync(target,code.join('\n'));
  code.length=1;
  await pixelsFor('controller',svg(controller(),170,52,'0 0 170 52'));
  code.push('static const lv_image_dsc_t controller={.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_ARGB8888,.w=170,.h=52,.stride=680},.data_size=sizeof art_controller,.data=art_controller};','');
  fs.writeFileSync(path.join(path.dirname(target),'cabinet_controller.inc'),code.join('\n'));
}
write().catch(e=>{console.error(e);process.exitCode=1});
