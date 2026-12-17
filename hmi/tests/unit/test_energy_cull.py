"""Conservative off-clip culling bounds for the Energy drawing primitives (#117)."""
from pathlib import Path
import os
import re
import shlex
import subprocess
import tempfile
import unittest

ENERGY = Path(__file__).resolve().parents[2] / "firmware/components/application/energy"

SOURCE = r"""
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include "energy_cull.h"

static double seg_dist(double px,double py,double ax,double ay,double bx,double by)
{
    const double dx=bx-ax,dy=by-ay,len2=dx*dx+dy*dy;
    double t=len2>0?((px-ax)*dx+(py-ay)*dy)/len2:0;
    if(t<0)t=0;
    if(t>1)t=1;
    const double cx=ax+t*dx-px,cy=ay+t*dy-py;
    return sqrt(cx*cx+cy*cy);
}
static int inside(const energy_box_t *b,int x,int y){return x>=b->x1&&x<=b->x2&&y>=b->y1&&y<=b->y2;}

int main(void)
{
    /* Hit test: inclusive edges, one pixel apart does not hit, ordering of the corners is irrelevant. */
    const energy_box_t clip={10,20,29,39};
    assert(energy_box_hits(&clip,10,20,10,20));
    assert(energy_box_hits(&clip,29,39,40,50));
    assert(!energy_box_hits(&clip,30,20,40,30));
    assert(!energy_box_hits(&clip,0,0,9,39));
    assert(!energy_box_hits(&clip,10,40,29,60));
    assert(!energy_box_hits(&clip,10,0,29,19));
    assert(energy_box_hits(&clip,29,39,10,20));            /* reversed corners */
    assert(energy_box_hits(&clip,-100,-100,100,100));      /* contains the clip */
    /* Property: every pixel a round-capped line of `width` can touch (distance to the segment up to
     * width/2 plus one pixel of antialiasing) is inside the line box, for horizontal, vertical and diagonal
     * segments of both directions and widths 1..5. */
    for(int width=1;width<=5;width++)
        for(int k=0;k<200;k++){
            const int ax=(k*37)%61-30,ay=(k*53)%47-20,bx=ax+((k%5)-2)*(k%23),by=ay+((k%7)-3)*(k%11);
            const energy_box_t box=energy_line_box(ax,ay,bx,by,width);
            for(int y=-80;y<=80;y++)for(int x=-80;x<=80;x++)
                if(seg_dist(x,y,ax,ay,bx,by)<=width/2.0+1.0)assert(inside(&box,x,y));
        }
    /* Arc and circle: the outer radius is the edge; a pixel within radius + 1 of the centre is inside. */
    for(int r=1;r<=60;r+=7){
        const energy_box_t box=energy_arc_box(5,-7,r);
        for(int y=-90;y<=90;y++)for(int x=-90;x<=90;x++)
            if(hypot(x-5,y+7)<=r+1.0)assert(inside(&box,x,y));
    }
    /* Rectangle (also a circle disc): the area plus a border/antialias margin. */
    const energy_box_t rb=energy_rect_box(10,10,19,14,2);
    assert(inside(&rb,10,10)&&inside(&rb,19,14)&&inside(&rb,9,9)&&inside(&rb,20,15));
    /* Triangle: bounding box of the three corners plus the margin. */
    const energy_box_t tb=energy_triangle_box(0,0,13,-8,13,8);
    assert(inside(&tb,0,0)&&inside(&tb,13,-8)&&inside(&tb,13,8)&&inside(&tb,-1,-9));
    /* A primitive far outside the clip is rejected, one at its edge is kept. */
    const energy_box_t far_box=energy_line_box(100,100,200,100,3);
    assert(!energy_box_hits(&clip,far_box.x1,far_box.y1,far_box.x2,far_box.y2));
    const energy_box_t near_box=energy_line_box(31,25,60,25,3);   /* cap and antialias margin reach x = 29 */
    assert(energy_box_hits(&clip,near_box.x1,near_box.y1,near_box.x2,near_box.y2));
    return 0;
}
"""


class EnergyCullTests(unittest.TestCase):
    def test_bounds_are_conservative(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            test = path / "test.c"
            test.write_text(SOURCE)
            exe = path / ("test.exe" if os.name == "nt" else "test")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(ENERGY), str(test), "-lm", "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

    def test_primitives_reject_before_building_descriptors(self):
        source = (ENERGY / "energy_overview.c").read_text(encoding="utf-8")
        for name in ("line", "rect", "arc", "artwork", "arrow"):
            # The definition, not a forward declaration: it is followed by an opening brace.
            start = re.search(rf"static void {name}\(lv_layer_t \*l[^;{{]*\)\s*\{{", source).start()
            body = source[start:source.index("\n}\n", start)]
            self.assertIn("if(!visible(l,", body, name)
            draw = "polyline(" if name == "arrow" else "lv_draw_"
            self.assertLess(body.index("if(!visible(l,"), body.index(draw), name)
        helper = source[source.index("static bool visible("):]
        helper = helper[:helper.index("\n}\n")]
        self.assertIn("GUI_PERF_COUNT(GUI_PERF_CULLED)", helper)
