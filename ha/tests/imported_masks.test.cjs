const {test}=require('node:test');
const assert=require('node:assert/strict');
const G=require('../src/climate-geometry.js');
const I=require('../src/climate-svg-import.js');
const rings=[[[0,0],[1,0],[1,1],[0,1]],[[.2,.2],[.4,.2],[.4,.4],[.2,.4]],[[.6,.6],[.8,.6],[.8,.8],[.6,.8]]];
const region={fill_rule:'evenodd',rings};
const circle=n=>Array.from({length:n},(_,i)=>[.5+.4*Math.cos(i*2*Math.PI/n),.5+.4*Math.sin(i*2*Math.PI/n)]);

test('parser output is accepted by the runtime with holes and all numeric points preserved',()=>{
 const result=I.parse('<svg viewBox="20 10 100 100"><path id="house" fill-rule="evenodd" d="M20 10 H120 V110 H20 Z M40 30 60 30 60 50 40 50 Z M80 70 L100 70 100 90 80 90 Z"/></svg>');
 assert.deepEqual(result.errors,[]);
 assert.deepEqual(result.regions.house,region);
 const r=G.normalizeSurface({regions:result.regions,bindings:{house:'ha:floor'}},['ha:floor']);
 assert.deepEqual(r.errors,[]);
 assert.deepEqual(r.surface.regions,result.regions);
 assert.deepEqual(r.surface.bindings,{house:'ha:floor'});
 assert.equal(G.MAX_REGIONS,I.LIMITS.regions);
 assert.equal(G.MAX_REGION_RINGS,I.LIMITS.rings);
 assert.equal(G.MAX_RING_VERTICES,I.LIMITS.ringVertices);
 assert.equal(G.MAX_REGION_SURFACE_VERTICES,I.LIMITS.vertices);
});

test('imported shapes retain even-odd rings above polygon editor bounds; normalize without mutating',()=>{
 const large=circle(324);
 const raw={regions:{house:region,detail:{fill_rule:'evenodd',rings:[large]},unused:region,orphan:region},
  bindings:{house:'ha:floor',detail:'ha:floor',orphan:'gone'}};
 const snapshot=structuredClone(raw);
 const {surface,errors}=G.normalizeSurface(raw,['ha:floor']);
 assert.equal(errors.length,1);
 assert.deepEqual(surface.regions.house,region);
 assert.equal(surface.regions.detail.rings[0].length,324);
 assert.equal(G.validPolygon(large),false);
 assert.deepEqual(surface.bindings,{house:'ha:floor',detail:'ha:floor'});
 assert.ok(surface.regions.unused);assert.ok(surface.regions.orphan);
 surface.regions.house.rings[0][0][0]=.1;
 assert.deepEqual(raw,snapshot);
 const returned=G.normalizeSurface(raw,['ha:floor','gone']);
 assert.equal(returned.surface.bindings.orphan,'gone');
});

test('validate region and cap aggregate complexity; no arbitrary path strings or prototype IDs',()=>{
 for(const invalid of [{fill_rule:'nonzero',rings},{fill_rule:'evenodd',rings:[]},{fill_rule:'evenodd',rings:[[[0,0],[1,1],[0,0]]]},{fill_rule:'evenodd',rings:[[[0,0],[1,1],[NaN,1]]]},{fill_rule:'evenodd',rings:['M0 0 L1 0 Z']}])assert.equal(G.validRegion(invalid),false);
 assert.equal(G.validRegion(region),true);
 const invalid=G.normalizeSurface({regions:JSON.parse('{"__proto__":{"fill_rule":"evenodd","rings":[]},"bad id":{"fill_rule":"evenodd","rings":[]}}')},[]);
 assert.equal(invalid.errors.length,2);
 assert.deepEqual(invalid.surface.regions,{});
 const oversize=Object.fromEntries(Array.from({length:257},(_,i)=>['p'+i,region]));
 const result=G.normalizeSurface({regions:oversize},[]);
 assert.equal(result.errors.length,1);assert.deepEqual(result.surface.regions,{});
 const many=circle(2048);
 assert.equal(G.validRegion({fill_rule:'evenodd',rings:[many]}),true);
 assert.equal(G.validRegion({fill_rule:'evenodd',rings:[many.concat([[0,0]])]}),false);
 assert.equal(G.validRegion({fill_rule:'evenodd',rings:Array(65).fill(rings[0])}),false);
 const aggregate=Object.fromEntries(Array.from({length:10},(_,i)=>['p'+i,{fill_rule:'evenodd',rings:[many]}]));
 const a=G.normalizeSurface({regions:aggregate},[]);
 assert.equal(a.errors.length,1);assert.deepEqual(a.surface.regions,{});
});

test('reject unknown region bindings, forbidden IDs and invalid targets; retain other bindings',()=>{
 const raw={regions:{house:region,room:region},bindings:JSON.parse('{"house":"ha:floor","room":123,"missing":"ha:floor","__proto__":"ha:floor"}')};
 const r=G.normalizeSurface(raw,['ha:floor']);
 assert.equal(r.errors.length,3);assert.deepEqual(r.surface.bindings,{house:'ha:floor'});
 assert.equal(G.validRegionId('constructor'),false);
 assert.equal(G.validRegionId('toString'),false);
 assert.equal(G.validRegionId('prototype'),false);
});
