const {test}=require('node:test');
const assert=require('node:assert/strict');
const g=require('../src/climate-geometry.js');
const sq=(x,y,s)=>[[x,y],[x+s,y],[x+s,y+s],[x,y+s]];
const plain=v=>JSON.parse(JSON.stringify(v));

test('normalized points accept the exact 0 and 1 boundaries and reject everything else',()=>{
 for(const p of [[0,0],[1,1],[0,1],[0.5,0.25]])assert.equal(g.validPoint(p),true);
 for(const p of [[-0.0001,0],[1.0001,0],[NaN,0],[0,Infinity],['0',0],[0],[0,0,0],null,undefined,{x:0,y:0}])assert.equal(g.validPoint(p),false,JSON.stringify(p));
});
test('pointer positions map to normalized coordinates and clamp to the image',()=>{
 const box={left:100,top:50,width:400,height:200};
 assert.deepEqual(g.pointerToNormalized({clientX:300,clientY:150},box),[0.5,0.5]);
 assert.deepEqual(g.pointerToNormalized({clientX:100,clientY:50},box),[0,0]);
 assert.deepEqual(g.pointerToNormalized({clientX:900,clientY:-40},box),[1,0]);
 assert.equal(g.pointerToNormalized({clientX:1,clientY:1},{left:0,top:0,width:0,height:10}),null);
 assert.equal(g.pointerToNormalized({clientX:NaN,clientY:1},box),null);
});
test('polygon validation: size, area, self-intersection and repeated points',()=>{
 assert.equal(g.validPolygon(sq(0.1,0.1,0.2)),true);
 assert.equal(g.validPolygon([[0,0],[1,0],[0.5,1]]),true);
 assert.equal(g.validPolygon([[0,0],[1,0]]),false);
 assert.equal(g.validPolygon([[0,0],[0.5,0.5],[1,1]]),false,'zero area');
 assert.equal(g.validPolygon([[0,0],[1,1],[1,0],[0,1]]),false,'bow-tie');
 assert.equal(g.validPolygon([[0,0],[0,0],[1,0],[1,1]]),false,'repeated vertex');
 assert.equal(g.validPolygon(Array.from({length:g.MAX_VERTICES+1},(_,i)=>[i/(g.MAX_VERTICES+1),i%2?0.1:0])),false,'too many');
 assert.equal(g.validPolygon('x'),false);
});
test('a mask polygon may have holes only when each hole lies inside the outline and holes do not touch',()=>{
 const outer=sq(0.1,0.1,0.8);
 assert.equal(g.validMask({outer,holes:[sq(0.2,0.2,0.1),sq(0.5,0.5,0.1)]}),true);
 assert.equal(g.validMask({outer,holes:[]}),true);
 assert.equal(g.validMask({outer}),true);
 assert.equal(g.validMask({outer,holes:[sq(0.85,0.85,0.2)]}),false,'hole leaves the outline');
 assert.equal(g.validMask({outer,holes:[sq(0.2,0.2,0.3),sq(0.4,0.4,0.3)]}),false,'overlapping holes');
 assert.equal(g.validMask({outer,holes:new Array(g.MAX_HOLES+1).fill(sq(0.2,0.2,0.01))}),false);
 assert.equal(g.validMask({outer:[[0,0]]}),false);
});
test('point in mask honours holes and treats the outline as inside',()=>{
 const m={outer:sq(0.1,0.1,0.8),holes:[sq(0.4,0.4,0.2)]};
 assert.equal(g.pointInMask([0.2,0.2],m),true);
 assert.equal(g.pointInMask([0.5,0.5],m),false,'inside the hole');
 assert.equal(g.pointInMask([0.1,0.5],m),true,'on the outline');
 assert.equal(g.pointInMask([0.05,0.5],m),false);
 assert.equal(g.pointInMask([0,0],null),false);
});
test('hit test finds the nearest vertex within the radius only',()=>{
 const poly=sq(0.2,0.2,0.4);
 assert.equal(g.nearestVertex(poly,[0.61,0.21],0.03),1);
 assert.equal(g.nearestVertex(poly,[0.4,0.4],0.03),-1);
 assert.equal(g.nearestVertex(poly,[0.2,0.2],0),0,'exact hit with zero radius');
});
test('editing helpers are immutable and refuse results that would be invalid',()=>{
 const poly=sq(0.2,0.2,0.4),before=plain(poly);
 const moved=g.movePoint(poly,2,[0.9,0.9]);
 assert.deepEqual(moved[2],[0.9,0.9]);assert.deepEqual(poly,before);
 assert.equal(g.movePoint(poly,2,[0.2,0.2]),null,'would collapse');
 assert.equal(g.movePoint(poly,9,[0.5,0.5]),null);
 assert.equal(g.movePoint(poly,0,[2,0]),null);
 assert.equal(g.insertPoint(poly,1,[0.6,0.4]).length,5);
 assert.equal(g.insertPoint(poly,1,[0.6,0.2]),null,'repeats a vertex');
 assert.equal(g.removePoint(poly,0).length,3);
 assert.equal(g.removePoint(g.removePoint(poly,0),0),null,'below three vertices');
 assert.deepEqual(poly,before);
});
test('surface config: markers, masks and image reference are validated and unknown zones are kept out',()=>{
 const cfg={image:{ref:'/local/smarthome/floor-1.jpg',width:1600,height:900},markers:{room_a:[0,1],room_b:[0.5,0.5]},masks:{room_a:[{outer:sq(0.1,0.1,0.2)}]}};
 const ok=g.normalizeSurface(cfg,['room_a','room_b']);
 assert.deepEqual(ok.errors,[]);assert.deepEqual(ok.surface.markers.room_a,[0,1]);
 assert.deepEqual(ok.surface.masks.room_a,[{outer:sq(0.1,0.1,0.2),holes:[]}]);
 const bad=g.normalizeSurface({...cfg,markers:{room_a:[2,2],ghost:[0.1,0.1]},masks:{room_b:[{outer:[[0,0]]}]}},['room_a','room_b']);
 assert.equal(bad.errors.length,3);
 assert.deepEqual(bad.surface.markers,{});assert.deepEqual(bad.surface.masks,{});
 assert.deepEqual(g.normalizeSurface(undefined,[]).surface,{image:null,markers:{},masks:{}});
 assert.deepEqual(g.normalizeSurface(undefined,[]).errors,[]);
 assert.equal(g.normalizeSurface('x',[]).errors.length,1);
});
test('image references are opaque local paths: no inline data, markup, scripts or foreign hosts',()=>{
 for(const r of ['/local/smarthome/a.jpg','/api/image/serve/abc123/original','/local/a_b-c.PNG'])assert.equal(g.validImageRef(r),true,r);
 for(const r of ['data:image/svg+xml;base64,AAAA','<svg onload=x>','https://evil.example/a.jpg','//evil.example/a.jpg','javascript:alert(1)','/local/../secret','/local/a b.jpg','','/local/'+'a'.repeat(300),null,7])assert.equal(g.validImageRef(r),false,String(r));
 assert.equal(g.normalizeSurface({image:{ref:'data:image/png;base64,AA',width:1,height:1}},[]).errors.length,1);
 assert.equal(g.normalizeSurface({image:{ref:'/local/a.jpg',width:0,height:5}},[]).errors.length,1);
});
test('layout geometry is versioned; unknown versions and prototype keys are rejected',()=>{
 assert.equal(g.GEOMETRY_VERSION,1);
 const r=g.normalizeLayout({geometry_version:1,surfaces:{overview:{markers:{}},'ha:floor_1':{markers:{room_a:[0.5,0.5]}}}},{overview:[],'ha:floor_1':['room_a']});
 assert.deepEqual(r.errors,[]);assert.deepEqual(r.layout.surfaces['ha:floor_1'].markers.room_a,[0.5,0.5]);
 assert.equal(g.normalizeLayout({geometry_version:2,surfaces:{}},{}).errors.length,1);
 assert.equal(g.normalizeLayout({surfaces:{}},{}).errors.length,1);
 assert.deepEqual(g.normalizeLayout(undefined,{}).layout,{geometry_version:1,surfaces:{}});
 assert.equal(g.normalizeLayout(JSON.parse('{"geometry_version":1,"surfaces":{"__proto__":{"markers":{}}}}'),{}).errors.length,1);
 assert.equal(Object.keys(g.normalizeLayout({geometry_version:1,surfaces:{unknown_floor:{}}},{overview:[]}).layout.surfaces).length,0);
});
test('guards found by mutation checks: nested path traversal, hole fully outside, oversized image',()=>{
 assert.equal(g.validImageRef('/local/a/../b.jpg'),false);
 assert.equal(g.validImageRef('/local/a//b.jpg'),false);
 assert.equal(g.validMask({outer:sq(0.1,0.1,0.2),holes:[sq(0.6,0.6,0.1)]}),false,'hole fully outside the outline');
 assert.equal(g.normalizeSurface({image:{ref:'/local/a.jpg',width:g.MAX_DIMENSION||16384,height:16384}},[]).errors.length,0);
 assert.equal(g.normalizeSurface({image:{ref:'/local/a.jpg',width:16385,height:100}},[]).errors.length,1);
});

test('cover alignment preserves the reference canvas, with bounded pan and uniform zoom',()=>{
 const image={ref:'/local/plan.png',width:800,height:400};
 const center={aspect_ratio:1,zoom:1,pan_x:.5,pan_y:.5};
 assert.deepEqual(g.imagePlacement(image,center),{width:2,height:1,left:-.5,top:0});
 assert.deepEqual(g.imagePlacement(image,{...center,pan_x:0}),{width:2,height:1,left:0,top:0});
 assert.deepEqual(g.imagePlacement(image,{...center,pan_x:1}),{width:2,height:1,left:-1,top:0});
 assert.deepEqual(g.imagePlacement({...image,width:400,height:800},{...center,aspect_ratio:2}),{width:1,height:4,left:0,top:-1.5});
 assert.deepEqual(g.imagePlacement(image,{...center,zoom:2,pan_y:1}),{width:4,height:2,left:-1.5,top:-1});
 assert.deepEqual(g.imagePlacement(image,{...center,aspect_ratio:2}),{width:1,height:1,left:0,top:0});
 assert.equal(g.imagePlacement(image,{...center,zoom:0}),null);
 assert.equal(g.imagePlacement({...image,width:0},center),null);
 assert.equal(g.imagePlacement(null,center),null);
 assert.equal(g.imagePlacement({...image,width:0.5},center),null);
 assert.equal(g.imagePlacement({...image,width:16385},center),null);
});
test('optional alignment survives normalization and JSON round-trip; invalid alignment fails closed',()=>{
 const image={ref:'/local/plan.png',width:800,height:400};
 const alignment={aspect_ratio:1,zoom:1.5,pan_x:0,pan_y:1};
 const cfg={image,alignment,markers:{room:[.2,.4]},masks:{room:[{outer:sq(.1,.1,.2)}]}};
 const result=g.normalizeSurface(cfg,['room']);
 assert.deepEqual(result.errors,[]);
 assert.deepEqual(result.surface.alignment,alignment);
 assert.deepEqual(result.surface.markers,cfg.markers);
 assert.deepEqual(g.normalizeSurface(plain(result.surface),['room']),result);
 assert.notEqual(result.surface.alignment,alignment);
 assert.equal(g.normalizeSurface({alignment},[]).surface.alignment.aspect_ratio,1,'preserve reference even without image');
 assert.equal(g.normalizeSurface({image},[]).surface.alignment,undefined,'legacy unchanged');
 for(const invalid of [null,{}, {...alignment,aspect_ratio:0},{...alignment,aspect_ratio:Infinity},{...alignment,aspect_ratio:1e20},{...alignment,zoom:.9},{...alignment,zoom:9},{...alignment,pan_x:-.1},{...alignment,pan_y:1.1},{...alignment,pan_x:'0'}]){
  const r=g.normalizeSurface({image,alignment:invalid},[]);
  assert.deepEqual(r.errors,['invalid image alignment']);assert.equal(r.surface.image,null);
 }
});
