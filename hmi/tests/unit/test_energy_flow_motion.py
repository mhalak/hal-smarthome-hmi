"""Host test for the qualitative, wrap-safe Energy flow animation model."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

MAIN=Path(__file__).resolve().parents[3]/"hmi/firmware/components/application/energy"

class EnergyFlowMotionTests(unittest.TestCase):
    def test_motion(self):
        src=r"""
#include <assert.h>
#include <stdint.h>
#include "energy_flow_motion.h"
int main(void){
    energy_display_reading_t r={ENERGY_DISPLAY_VALID,100};
    assert(energy_pv_motion(r)==ENERGY_MOTION_RIGHT);
    assert(energy_grid_motion(r)==ENERGY_MOTION_LEFT);
    r.watts=-100;
    assert(energy_pv_motion(r)==ENERGY_MOTION_STOP);
    assert(energy_grid_motion(r)==ENERGY_MOTION_RIGHT);
    r.watts=0;
    assert(energy_grid_motion(r)==ENERGY_MOTION_STOP);
    assert(energy_pv_motion(r)==ENERGY_MOTION_STOP);
    r.watts=100;
    r.state=ENERGY_DISPLAY_STALE;
    assert(energy_grid_motion(r)==ENERGY_MOTION_STOP);
    assert(energy_pv_motion(r)==ENERGY_MOTION_STOP);
    r.state=ENERGY_DISPLAY_INVALID;
    assert(energy_grid_motion(r)==ENERGY_MOTION_STOP);
    r.state=ENERGY_DISPLAY_MISSING;
    assert(energy_grid_motion(r)==ENERGY_MOTION_STOP);
    r.state=ENERGY_DISPLAY_VALID;
    r.watts=NAN;
    assert(energy_grid_motion(r)==ENERGY_MOTION_STOP);
    assert(energy_motion_position(ENERGY_MOTION_STOP,0,100,0)==-1);
    assert(energy_motion_position(ENERGY_MOTION_RIGHT,0,100,0)==0);
    assert(energy_motion_position(ENERGY_MOTION_RIGHT,500,100,0)==50);
    assert(energy_motion_position(ENERGY_MOTION_LEFT,500,100,0)==50);
    assert(energy_motion_position(ENERGY_MOTION_LEFT,0,100,0)==100);
    assert(energy_motion_position(ENERGY_MOTION_RIGHT,1000,100,0)==0);
    assert(energy_motion_position(ENERGY_MOTION_RIGHT,0,100,2)==66);
    assert(energy_motion_position(ENERGY_MOTION_RIGHT,0,-1,0)==-1);
    uint32_t t=UINT32_MAX-49;
    assert(energy_motion_elapsed(50,t)==100);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/"test.c"
            exe=Path(tmp)/("test.exe" if os.name=="nt" else "test")
            p.write_text(src,encoding="utf-8")
            cmd=shlex.split(os.environ.get("CC","cc"))+[
                "-std=c99","-Wall","-Wextra","-Werror","-pedantic",
                "-I",str(MAIN),str(p),"-lm","-o",str(exe)]
            subprocess.run(cmd,check=True)
            subprocess.run([str(exe)],check=True)
