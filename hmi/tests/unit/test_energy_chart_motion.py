"""Energy curve projection, temporal alignment and animation budget."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

ENERGY = Path(__file__).resolve().parents[2] / "firmware/components/application/energy"

SOURCE = r"""
#include <assert.h>
#include "energy_chart_motion.h"

int main(void)
{
    /* A peak followed by a plateau and a gap. Every bucket centre survives. */
    float points[ENERGY_CHART_POINTS];
    float row[EVENT_WIDTH+1];
    for(int i=0;i<ENERGY_CHART_POINTS;i++)points[i]=-1;
    points[0]=80; points[1]=0; points[2]=30; points[3]=30; points[5]=20;
    points[47]=82;
    energy_curve_project(row,points,48);
    assert(row[0]==80 && row[15]==0 && row[31]==30 && row[46]==30 && row[720]==82);
    for(int x=1;x<=15;x++)assert(row[x]<=row[x-1] && row[x]>=0);
    for(int x=16;x<=31;x++)assert(row[x]>=row[x-1] && row[x]<=30);
    assert(row[14]<1.5f && row[16]<1.0f);
    for(int x=31;x<=46;x++)assert(row[x]==30);
    for(int x=47;x<720;x++)assert(row[x]==(x==77?20:-1));
    for(int i=0;i<24;i++)points[i]=i%6==0?-1:(float)(i*2);
    energy_curve_project(row,points,24);
    assert(row[720]==46 && row[31]==2 && row[63]==4 && row[0]<0);
    for(int x=31;x<=63;x++)assert(row[x]>=2 && row[x]<=4);

    assert(energy_curve_scroll(149,150,3600)>15 && energy_curve_scroll(149,150,3600)<16);
    assert(energy_curve_scroll(149,150,21600)>2 && energy_curve_scroll(149,150,21600)<3);
    assert(energy_curve_scroll(149,150,86400)>0 && energy_curve_scroll(149,150,86400)<1);
    assert(energy_curve_scroll(150,151,3600)==0);
    assert(energy_curve_scroll(150,149,3600)==0);
    assert(energy_curve_scroll(149,225,3600)==0);
    assert(energy_curve_ease(0)==0 && energy_curve_ease(200)==.5f && energy_curve_ease(400)==1);
    assert(energy_curve_ease(401)==1 && energy_curve_ease(50)<.125f);
    float old[EVENT_WIDTH+1];
    for(int i=0;i<=EVENT_WIDTH;i++){old[i]=fabsf(i-100.f);row[i]=fabsf(i-84.f);}
    assert(energy_curve_mix(old,row,92,16,.5f)==0); /* one moving peak */
    assert(energy_curve_mix(old,row,100,16,0)==0);
    assert(energy_curve_mix(old,row,84,16,1)==0);
    assert(energy_curve_mix(old,row,720,16,.5f)==row[712]);
    row[84]=-1;
    assert(energy_curve_mix(old,row,92,16,.5f)<0);
    assert(energy_curve_mix(old,row,84,0,.5f)<0);
    old[50]=-1;
    assert(energy_curve_mix(old,row,50,0,.5f)==row[50]);

    energy_frame_budget_t b={0};
    uint32_t now=UINT32_MAX-400;
    for(int i=0;i<42;i++)energy_frame_tick(&b,now+=25,25);
    assert(energy_frame_ready(&b));
    energy_frame_tick(&b,now+=70,25);
    assert(!energy_frame_ready(&b));
    for(int i=0;i<20;i++)energy_frame_tick(&b,now+=25,25);
    assert(!energy_frame_ready(&b));
    return 0;
}
"""


class EnergyChartMotionTests(unittest.TestCase):
    def test_motion(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "motion.c"
            src.write_text(SOURCE, encoding="utf-8")
            exe = src.with_suffix(".exe" if os.name == "nt" else "")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                                  "-I", str(ENERGY), str(src), "-lm", "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
