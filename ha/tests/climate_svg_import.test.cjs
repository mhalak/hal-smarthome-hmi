const {test}=require('node:test');
const assert=require('node:assert/strict');
const s=require('../src/climate-svg-import.js');
const svg=(body,vb='0 0 200 100')=>`<svg xmlns="http://www.w3.org/2000/svg" viewBox="${vb}">${body}</svg>`;
const codes=r=>r.errors.map(e=>e.code);
const ok=(r)=>{assert.deepEqual(r.errors,[]);return r;};

test('a simple path becomes one normalized ring; the closing point is dropped',()=>{
 const r=ok(s.parse(svg('<path id="mask_a" d="M0 0 L100 0 L100 50 L0 50 Z"/>')));
 assert.equal(r.svg_import_version,1);assert.deepEqual(r.view,{width:200,height:100});
 assert.deepEqual(r.regions.mask_a,{fill_rule:'evenodd',rings:[[[0,0],[0.5,0],[0.5,0.5],[0,0.5]]]});
});
test('H, V, implicit lineto after M, commas, exponents and a non-zero viewBox origin',()=>{
 const r=ok(s.parse(svg('<path id="p" d="M10,10 30,10 V30 H10 Z"/>','10 10 20 20')));
 assert.deepEqual(r.regions.p.rings,[[[0,0],[1,0],[1,1],[0,1]]]);
 assert.deepEqual(ok(s.parse(svg('<path id="e" d="M1e1 0 L2e1 0 L2e1 1E1Z"/>','0 0 20 20'))).regions.e.rings[0],[[0.5,0],[1,0],[1,0.5]]);
});
test('compound paths keep every ring in order: holes and disconnected parts, no simplification',()=>{
 const d='M0 0 H100 V100 H0 Z M20 20 V40 H40 V20 Z M120 10 H180 V60 H120 Z';
 const r=ok(s.parse(svg(`<path id="c" d="${d}"/>`)));
 assert.equal(r.regions.c.rings.length,3);
 assert.deepEqual(r.regions.c.rings[1],[[0.1,0.2],[0.1,0.4],[0.2,0.4],[0.2,0.2]]);
 assert.deepEqual(r.regions.c.rings[2][0],[0.6,0.1]);
 const noZ=ok(s.parse(svg('<path id="n" d="M0 0 H50 V50"/>')));
 assert.equal(noZ.regions.n.rings[0].length,3,'an open subpath is closed implicitly');
});
test('several paths and groups; g without transform is fine; extra presentation attributes are ignored',()=>{
 const r=ok(s.parse(svg('<title>x</title><g id="layer"><path id="a" fill="#f00" class="k" d="M0 0 H10 V10 Z"/><path id="b" d="M20 0 H30 V10 Z"/></g>')));
 assert.deepEqual(Object.keys(r.regions),['a','b']);
});
test('unsupported path commands are rejected with the command named',()=>{
 for(const [d,c] of [['M0 0 l10 0 l0 10 z','l'],['M0 0 C1 1 2 2 3 3 Z','C'],['M0 0 Q1 1 2 2 Z','Q'],['M0 0 A5 5 0 0 1 10 10 Z','A'],['M0 0 S1 1 2 2 Z','S'],['M0 0 m1 1 H5 V5 Z','m']]){
  const r=s.parse(svg(`<path id="p" d="${d}"/>`));
  assert.deepEqual(codes(r),['unsupported_command'],d);assert.equal(r.errors[0].detail,c);assert.deepEqual(r.regions,{});
 }
});
test('malformed path data is rejected',()=>{
 for(const d of ['','M0 0 L','L0 0 H10 V10 Z','M0 0 H10 V10 Z Z 5','M0 0 H1e999 V10 Z','M0 0 H abc V10 Z','M0 0 H10 V','M NaN 0 H10 V10 Z','M0 0 H10 V10 Z L5 5 L6']){
  assert.ok(codes(s.parse(svg(`<path id="p" d="${d}"/>`))).length>0,JSON.stringify(d));
 }
});
test('degenerate rings and out-of-view coordinates are rejected',()=>{
 assert.deepEqual(codes(s.parse(svg('<path id="p" d="M0 0 H10 Z"/>'))),['degenerate_ring']);
 assert.deepEqual(codes(s.parse(svg('<path id="p" d="M0 0 H10 H20 Z"/>'))),['degenerate_ring'],'collinear: zero area');
 assert.deepEqual(codes(s.parse(svg('<path id="p" d="M0 0 H300 V10 Z"/>'))),['out_of_view']);
 assert.deepEqual(codes(s.parse(svg('<path id="p" d="M-1 0 H10 V10 Z"/>'))),['out_of_view']);
 ok(s.parse(svg('<path id="p" d="M0 0 H200 V100 H0 Z"/>')));
});
test('self-touching rings are allowed for imports (bounded compound representation)',()=>{
 ok(s.parse(svg('<path id="bow" d="M0 0 L100 100 L100 0 L0 100 Z"/>')));
});
test('ids are required, well-formed and unique',()=>{
 assert.deepEqual(codes(s.parse(svg('<path d="M0 0 H10 V10 Z"/>'))),['missing_id']);
 assert.deepEqual(codes(s.parse(svg('<path id="1bad" d="M0 0 H10 V10 Z"/>'))),['invalid_id']);
 assert.deepEqual(codes(s.parse(svg('<path id="a" d="M0 0 H10 V10 Z"/><path id="a" d="M0 0 H10 V10 Z"/>'))),['duplicate_id']);
 assert.deepEqual(codes(s.parse(svg('<path id="__proto__" d="M0 0 H10 V10 Z"/>'))),['invalid_id']);
 assert.deepEqual(codes(s.parse(svg(''))),['no_regions']);
});
test('viewBox must be present, finite and positive',()=>{
 for(const vb of ['','0 0 0 10','0 0 10 -5','0 0 10','a b c d','0 0 1e400 5'])assert.ok(codes(s.parse(`<svg viewBox="${vb}"><path id="p" d="M0 0 H1 V1 Z"/></svg>`)).length>0,vb);
 assert.deepEqual(codes(s.parse('<svg><path id="p" d="M0 0 H1 V1 Z"/></svg>')),['invalid_viewbox']);
 assert.deepEqual(codes(s.parse('<g></g>')),['not_svg']);
});
test('active or foreign content is rejected with a specific code and nothing is returned',()=>{
 const cases=[
  ['<script>alert(1)</script>','unsupported_element'],['<style>p{}</style>','unsupported_element'],['<image href="x.png"/>','unsupported_element'],
  ['<use href="#a"/>','unsupported_element'],['<foreignObject><div/></foreignObject>','unsupported_element'],['<rect width="1" height="1"/>','unsupported_element'],
  ['<path id="p" d="M0 0 H1 V1 Z" onclick="x()"/>','unsupported_attribute'],['<path id="p" d="M0 0 H1 V1 Z" onload="x()"/>','unsupported_attribute'],
  ['<path id="p" d="M0 0 H1 V1 Z" href="http://evil"/>','unsupported_attribute'],['<path id="p" d="M0 0 H1 V1 Z" xlink:href="#a"/>','unsupported_attribute'],
  ['<path id="p" d="M0 0 H1 V1 Z" transform="scale(2)"/>','unsupported_transform'],['<g transform="translate(1)"><path id="p" d="M0 0 H1 V1 Z"/></g>','unsupported_transform'],
  ['<path id="p" d="M0 0 H1 V1 Z" style="fill:url(javascript:x)"/>','unsupported_attribute'],
 ];
 for(const [body,code] of cases){const r=s.parse(svg(body));assert.ok(codes(r).includes(code),body+' -> '+codes(r));assert.deepEqual(r.regions,{});}
 for(const pre of ['<!DOCTYPE svg [<!ENTITY x "y">]>','<?xml version="1.0"?><!DOCTYPE svg>'])assert.ok(codes(s.parse(pre+svg('<path id="p" d="M0 0 H1 V1 Z"/>'))).includes('unsupported_doctype'),pre);
 assert.ok(codes(s.parse(svg('<!-- hidden --><path id="p" d="M0 0 H1 V1 Z"/><![CDATA[x]]>'))).includes('unsupported_markup'));
});
test('limits: text size, regions, rings per region, vertices per ring and in total',()=>{
 assert.deepEqual(codes(s.parse('x'.repeat(s.LIMITS.bytes+1))),['too_large']);
 const many=n=>Array.from({length:n},(_,i)=>`<path id="r${i}" d="M0 0 H10 V10 Z"/>`).join('');
 assert.deepEqual(codes(s.parse(svg(many(s.LIMITS.regions+1)))),['too_many_regions']);
 assert.deepEqual(codes(s.parse(svg(`<path id="p" d="${'M0 0 H10 V10 Z '.repeat(s.LIMITS.rings+1)}"/>`))),['too_many_rings']);
 const ring=n=>'M0 0 '+Array.from({length:n},(_,i)=>`L${(i+1)%100+1} ${(i%2)+1}`).join(' ')+' Z';
 assert.deepEqual(codes(s.parse(svg(`<path id="p" d="${ring(s.LIMITS.ringVertices+1)}"/>`))),['too_many_vertices']);
 const total=s.LIMITS.vertices/s.LIMITS.ringVertices+1;
 const big=Array.from({length:Math.ceil(total)},(_,i)=>`<path id="b${i}" d="${ring(s.LIMITS.ringVertices-1)}"/>`).join('');
 assert.ok(codes(s.parse(svg(big))).includes('too_many_vertices'));
 assert.deepEqual(codes(s.parse(null)),['not_svg']);assert.deepEqual(codes(s.parse(42)),['not_svg']);
});
test('aspect ratio check against the surface image',()=>{
 const r=ok(s.parse(svg('<path id="p" d="M0 0 H10 V10 Z"/>')));
 assert.equal(s.aspectMatches(r,{width:1600,height:800}),true);
 assert.equal(s.aspectMatches(r,{width:1600,height:805}),true,'within 1%');
 assert.equal(s.aspectMatches(r,{width:1600,height:900}),false);
 assert.equal(s.aspectMatches(r,null),false);
});
test('errors never echo the markup, only codes and short element names',()=>{
 const r=s.parse(svg('<script>SECRET_PAYLOAD</script>'));
 assert.equal(JSON.stringify(r).includes('SECRET_PAYLOAD'),false);
});
test('guards found by mutation checks',()=>{
 const p='d="M0 0 H1 V1 Z"';
 assert.deepEqual(codes(s.parse(svg(`<path id="p" ${p} style="fill:red"/>`))),['unsupported_attribute'],'any style attribute');
 assert.deepEqual(codes(s.parse(svg(`<path id="p" ${p} data-x="javascript:alert(1)"/>`))),['unsupported_attribute'],'script URL in any attribute');
 assert.deepEqual(codes(s.parse(svg(`<path id="p" ${p} gradientTransform="scale(2)"/>`))),['unsupported_transform']);
 assert.deepEqual(codes(s.parse(svg(`<path id="constructor" ${p}/>`))),['invalid_id']);
 assert.deepEqual(codes(s.parse(svg(`<path id="p" ${p} fill-rule="nonzero"/>`))),['unsupported_fill_rule']);
 ok(s.parse(svg(`<path id="p" ${p} fill-rule="evenodd"/>`)));
 assert.ok(codes(s.parse(svg(`<path id="p" ${p}/><broken`))).includes('malformed_markup'));
 assert.ok(codes(s.parse(`<svg viewBox="0 0 2 2"></svg><path id="p" ${p}/>`)).includes('not_svg'),'path outside the svg element');
});
