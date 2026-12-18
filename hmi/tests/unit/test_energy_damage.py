"""Bounded Energy pulse damage (#118)."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ENERGY = Path(__file__).resolve().parents[2] / "firmware/components/application/energy"

SOURCE = r"""
#include <assert.h>
#include <stdlib.h>
#include "energy_damage.h"

static int covered(const energy_damage_t *d,energy_flow_point_t p){
    for(size_t i=0;i<d->count;i++){
        energy_box_t b=d->box[i];
        if(b.x1<=p.x-6 && b.x2>=p.x+6 && b.y1<=p.y-6 && b.y2>=p.y+6)return 1;
    }
    return 0;
}
int main(void){
    const energy_flow_point_t path[]={{0,0},{80,0},{80,60}};
    const energy_flow_point_t grid[]={{76,246},{221,246},{221,169}};
    const energy_flow_point_t house[]={{261,169},{221,169}};
    const unsigned spacing=energy_pulse_spacing(1390,13200);
    assert(energy_cable_length(grid,3)==216);
    assert(energy_cable_length(house,2)==40);
    for(unsigned t=0;t<spacing*4;t++){
        const unsigned in=energy_cable_first(216,ENERGY_FLOW_TO_BUS,spacing,t);
        const unsigned out=energy_cable_first(40,ENERGY_FLOW_FROM_BUS,spacing,t);
        assert((in+spacing-216%spacing)%spacing==out);
        assert(out==t%spacing);
    }
    for(int side=-1;side<=1;side+=2){
        const energy_flow_point_t bend[]={{0,0},{80,0},{80,side*60}};
        energy_flow_point_t last={0,0};
        for(unsigned i=0;i<134;i++){
            energy_chevron_t a=energy_cable_at(bend,3,ENERGY_FLOW_TO_BUS,i);
            energy_chevron_t b=energy_cable_at(bend,3,ENERGY_FLOW_FROM_BUS,134-i);
            assert(a.p.x==b.p.x&&a.p.y==b.p.y&&a.dx==-b.dx&&a.dy==-b.dy);
            assert(abs(a.p.x-last.x)<=1&&abs(a.p.y-last.y)<=1);
            if(i==77)assert(a.dx>0&&a.dy*side>0&&a.p.x==76&&a.p.y==4*side);
            last=a.p;
        }
        for(unsigned rev=1;rev<=2;rev++){
            for(unsigned start=0;start<140;start++){
                energy_damage_t damage={0};
                for(unsigned phase=start;phase<=start+10;phase+=5){
                    assert(energy_damage_add(&damage,bend,3,(energy_flow_t)rev,75,phase));
                    for(unsigned prev=start;prev<=phase;prev+=5){
                        unsigned first=energy_cable_first(134,(energy_flow_t)rev,75,prev);
                        for(unsigned i=first;i<134;i+=75)
                            assert(covered(&damage,energy_cable_at(bend,3,(energy_flow_t)rev,i).p));
                    }
                }
            }
        }
    }
    energy_damage_t d={0};
    assert(energy_damage_add(&d,path,3,ENERGY_FLOW_IDLE,0,50)&&!d.count);
    assert(energy_damage_add(&d,path,3,ENERGY_FLOW_TO_BUS,1,1));
    assert(!energy_damage_worthwhile(&d,10));
    for(unsigned i=0;i<ENERGY_MAX_DAMAGE;i++)
        assert(energy_damage_merge(&d,(energy_box_t){500,500,500,500}));
    d.count=0;
    for(int i=0;i<ENERGY_MAX_DAMAGE;i++)
        assert(energy_damage_merge(&d,(energy_box_t){i*30,0,i*30+10,10}));
    assert(!energy_damage_merge(&d,(energy_box_t){500,500,500,500}));
    assert(energy_damage_worthwhile(&d,10000));
    return 0;
}
"""


class EnergyDamageTests(unittest.TestCase):
    def test_pulse_coverage_and_fallback(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            test = path / "test.c"
            test.write_text(SOURCE)
            exe = path / ("test.exe" if os.name == "nt" else "test")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic", "-O1", "-UNDEBUG",
                "-I", str(ENERGY), str(test), "-lm", "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
