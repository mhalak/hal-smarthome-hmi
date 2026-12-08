"""Host tests for the per-phase load model (PHASES card and current chart)."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
MAIN = ROOT / "hmi/firmware/components/application/energy"

SOURCE = r"""
#include <assert.h>
#include <math.h>
#include <string.h>
#include "energy_phase.h"
#define V(w) ((energy_display_reading_t){ENERGY_DISPLAY_VALID,(w)})
static const energy_display_reading_t none={ENERGY_DISPLAY_MISSING,NAN};
static energy_display_data_t phases(energy_display_reading_t a1,energy_display_reading_t a2,
                                    energy_display_reading_t a3,energy_display_reading_t w1,
                                    energy_display_reading_t w2,energy_display_reading_t w3)
{
    energy_display_data_t d={0};
    d.phase_current[0]=a1; d.phase_current[1]=a2; d.phase_current[2]=a3;
    d.phase_power[0]=w1; d.phase_power[1]=w2; d.phase_power[2]=w3;
    return d;
}
static bool near(double a,double b){ return fabs(a-b)<1e-9; }
static void text_is(const char *got,const char *want){ assert(!strcmp(got,want)); }
int main(void){
    char s[48];
    const energy_display_reading_t stale={ENERGY_DISPLAY_STALE,10.0},
        invalid={ENERGY_DISPLAY_INVALID,10.0},nan_valid={ENERGY_DISPLAY_VALID,NAN};

    /* The fuse falls back to 25 A outside 6..63 A; the kW limit is fuse x 230 V. */
    assert(energy_fuse_amps(25)==25 && energy_fuse_amps(6)==6 && energy_fuse_amps(63)==63);
    assert(energy_fuse_amps(0)==25 && energy_fuse_amps(5)==25 && energy_fuse_amps(64)==25);
    assert(near(energy_phase_limit(ENERGY_UNIT_A,25),25.0) && near(energy_phase_limit(ENERGY_UNIT_KW,25),5750.0));
    assert(near(energy_phase_limit(ENERGY_UNIT_KW,0),5750.0));

    /* Measured values, each against its own limit. */
    energy_display_data_t d=phases(V(12.5),V(3.1),V(18.9),V(2850.0),V(-700.0),V(4350.0));
    energy_phase_load_t p=energy_phase_load(&d,0,ENERGY_UNIT_A,25);
    assert(p.valid && !p.estimated && near(p.value,12.5) && near(p.fraction,0.5) && p.level==ENERGY_LOAD_NORMAL);
    energy_format_phase_value(s,sizeof s,p,ENERGY_UNIT_A); text_is(s,"12.5 A");
    energy_format_phase_share(s,sizeof s,p,ENERGY_UNIT_A,25); text_is(s,"50 % of 25 A");
    p=energy_phase_load(&d,0,ENERGY_UNIT_KW,25);
    assert(p.valid && !p.estimated && near(p.value,2850.0) && near(p.fraction,2850.0/5750.0));
    energy_format_phase_value(s,sizeof s,p,ENERGY_UNIT_KW); text_is(s,"2.85 kW");
    energy_format_phase_share(s,sizeof s,p,ENERGY_UNIT_KW,25); text_is(s,"50 % of 5.75 kW");
    /* A phase exporting shows signed power; the share uses its magnitude. */
    p=energy_phase_load(&d,1,ENERGY_UNIT_KW,25);
    assert(p.valid && near(p.value,-700.0) && near(p.fraction,700.0/5750.0));
    energy_format_phase_value(s,sizeof s,p,ENERGY_UNIT_KW); text_is(s,"-0.70 kW");
    /* Above 80 % amber, above 100 % red; exactly 80 % and 100 % are not yet. */
    assert(energy_load_level(0.8)==ENERGY_LOAD_NORMAL && energy_load_level(0.81)==ENERGY_LOAD_HIGH);
    assert(energy_load_level(1.0)==ENERGY_LOAD_HIGH && energy_load_level(1.01)==ENERGY_LOAD_OVER);
    p=energy_phase_load(&d,2,ENERGY_UNIT_A,20);
    assert(p.level==ENERGY_LOAD_HIGH);
    p=energy_phase_load(&d,2,ENERGY_UNIT_A,16);
    assert(p.level==ENERGY_LOAD_OVER && near(p.fraction,18.9/16.0));
    energy_format_phase_share(s,sizeof s,p,ENERGY_UNIT_A,16); text_is(s,"118 % of 16 A");

    /* Valid zero is data. */
    d=phases(V(0.0),none,none,V(0.0),none,none);
    p=energy_phase_load(&d,0,ENERGY_UNIT_A,25);
    assert(p.valid && near(p.value,0.0) && near(p.fraction,0.0));
    energy_format_phase_value(s,sizeof s,p,ENERGY_UNIT_A); text_is(s,"0.0 A");
    energy_format_phase_value(s,sizeof s,energy_phase_load(&d,0,ENERGY_UNIT_KW,25),ENERGY_UNIT_KW); text_is(s,"0.00 kW");

    /* Only the other quantity: estimated at 230 V and marked. */
    d=phases(V(10.0),none,none,none,V(-460.0),none);
    p=energy_phase_load(&d,0,ENERGY_UNIT_KW,25);
    assert(p.valid && p.estimated && near(p.value,2300.0));
    energy_format_phase_value(s,sizeof s,p,ENERGY_UNIT_KW); text_is(s,"~2.30 kW");
    p=energy_phase_load(&d,1,ENERGY_UNIT_A,25);
    assert(p.valid && p.estimated && near(p.value,2.0));
    energy_format_phase_value(s,sizeof s,p,ENERGY_UNIT_A); text_is(s,"~2.0 A");

    /* Missing, stale, invalid, non-finite and negative currents never show. */
    const energy_display_reading_t bad[]={none,stale,invalid,nan_valid};
    for(size_t i=0;i<4;i++){
        d=phases(bad[i],V(-1.0),none,bad[i],none,none);
        for(size_t j=0;j<2;j++){
            p=energy_phase_load(&d,j,ENERGY_UNIT_A,25);
            assert(!p.valid && near(p.fraction,0.0));
            assert(!energy_phase_load(&d,j,ENERGY_UNIT_KW,25).valid);
        }
        assert(!energy_phases_available(&d));
    }
    energy_format_phase_value(s,sizeof s,p,ENERGY_UNIT_A); text_is(s,"-- A");
    energy_format_phase_value(s,sizeof s,p,ENERGY_UNIT_KW); text_is(s,"-- kW");
    energy_format_phase_share(s,sizeof s,p,ENERGY_UNIT_A,25); text_is(s,"-- % of 25 A");
    assert(!energy_phase_load(NULL,0,ENERGY_UNIT_A,25).valid && !energy_phase_load(&d,3,ENERGY_UNIT_A,25).valid);
    assert(!energy_phases_available(NULL));
    d=phases(none,none,none,none,none,V(100.0));
    assert(energy_phases_available(&d));

    /* Imbalance needs all three phases. */
    double v=-1;
    d=phases(V(12.4),V(3.1),V(18.9),none,none,none);
    assert(energy_phase_imbalance(&d,ENERGY_UNIT_A,&v) && near(v,15.8));
    energy_format_imbalance(s,sizeof s,&d,ENERGY_UNIT_A); text_is(s,"Imbalance 15.8 A");
    energy_format_imbalance(s,sizeof s,&d,ENERGY_UNIT_KW); text_is(s,"Imbalance 3.63 kW");
    d.phase_current[1]=none;
    assert(!energy_phase_imbalance(&d,ENERGY_UNIT_A,&v));
    energy_format_imbalance(s,sizeof s,&d,ENERGY_UNIT_A); text_is(s,"Imbalance --");

    energy_format_fuse(s,sizeof s,ENERGY_UNIT_A,25); text_is(s,"Fuse 3 x 25 A");
    energy_format_fuse(s,sizeof s,ENERGY_UNIT_KW,25); text_is(s,"Limit 3 x 5.75 kW");
    energy_format_fuse(s,sizeof s,ENERGY_UNIT_KW,16); text_is(s,"Limit 3 x 3.68 kW");

    /* Current chart: the step keeps the fuse and every point on three steps. */
    energy_display_hour_t h[ENERGY_CHART_POINTS];
    for(size_t i=0;i<ENERGY_CHART_POINTS;i++)h[i]=(energy_display_hour_t){none,none,none,{none,none,none}};
    assert(energy_current_step(NULL,0,25)==10 && energy_current_step(h,48,25)==10);
    assert(energy_current_step(h,48,32)==12 && energy_current_step(h,48,63)==25 && energy_current_step(h,48,6)==2);
    h[10].phase[2]=V(41.0);
    h[11].phase[1]=stale; h[11].phase[1].watts=500.0;
    assert(energy_current_step(h,48,25)==15);
    assert(energy_current_y(0.0,10,330,76)==406 && energy_current_y(30.0,10,330,76)==330);
    assert(energy_current_y(-5.0,10,330,76)==406 && energy_current_y(99.0,10,330,76)==330);
    assert(energy_current_y(25.0,10,330,76)==343);
    return 0;
}
"""


class EnergyPhaseTests(unittest.TestCase):
    def test_phase_load(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "test.c"
            exe = Path(tmp) / ("test.exe" if os.name == "nt" else "test")
            p.write_text(SOURCE, encoding="utf-8")
            cmd = shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(MAIN), str(p), "-lm", "-o", str(exe)]
            subprocess.run(cmd, check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
