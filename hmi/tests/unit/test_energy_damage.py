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
    for(unsigned rev=1;rev<=2;rev++){
        for(unsigned start=0;start<140;start++){
            energy_damage_t d={0};
            for(unsigned tick=0;tick<3;tick++){
                unsigned phase=start+tick*5;
                assert(energy_damage_add(&d,path,3,(energy_flow_t)rev,75,phase));
                for(unsigned prev=start;prev<=phase;prev+=5){
                    for(unsigned i=prev%75;i<140;i+=75){
                        energy_flow_point_t p;
                        assert(energy_flow_pulse_point(path,3,(energy_flow_t)rev,i,&p));
                        assert(covered(&d,p));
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
