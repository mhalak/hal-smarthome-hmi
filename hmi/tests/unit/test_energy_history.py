"""Host tests for the on-device energy history ring (live chart source)."""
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
#include "energy_history.h"
#define V(w) ((energy_display_reading_t){ENERGY_DISPLAY_VALID,(w)})
#define SLOT UINT64_C(75000)
#define HOUR UINT64_C(3600000)
static energy_display_data_t sample(energy_display_reading_t pv,energy_display_reading_t house,
                                    energy_display_reading_t grid)
{
    energy_display_data_t d={0};
    d.pv=pv; d.house=house; d.grid=grid;
    return d;
}
static bool missing(energy_display_reading_t r){ return r.state==ENERGY_DISPLAY_MISSING; }
static bool is(energy_display_reading_t r,double w){ return r.state==ENERGY_DISPLAY_VALID&&fabs(r.watts-w)<1e-3; }
static energy_history_t h;
static energy_display_hour_t out[ENERGY_CHART_POINTS];
static void grid_at(uint64_t t,double w){
    const energy_display_reading_t none={ENERGY_DISPLAY_MISSING,NAN};
    energy_display_data_t d=sample(none,V(w>0?w:0.0),V(w));
    energy_history_add(&h,t,&d);
}
int main(void){
    const energy_display_reading_t none={ENERGY_DISPLAY_MISSING,NAN},
        stale={ENERGY_DISPLAY_STALE,5000.0},invalid={ENERGY_DISPLAY_INVALID,5000.0},
        nan_valid={ENERGY_DISPLAY_VALID,NAN};
    /* One rolling buffer at the finest resolution: 48 slots per hour, 24 h. */
    assert(ENERGY_HISTORY_SLOT_MS==75000 && ENERGY_HISTORY_SLOTS==1152 && ENERGY_CHART_POINTS==48);
    assert(energy_history_span_slots(ENERGY_SPAN_1H)==48);
    assert(energy_history_span_slots(ENERGY_SPAN_6H)==288);
    assert(energy_history_span_slots(ENERGY_SPAN_24H)==1152);
    assert(energy_history_span_slots((energy_history_span_t)99)==1152);

    energy_history_reset(&h);
    /* Nothing recorded yet: no history at all. */
    assert(energy_history_view(&h,ENERGY_SPAN_1H,out)==0);
    assert(energy_history_view(NULL,ENERGY_SPAN_1H,out)==0 && energy_history_view(&h,ENERGY_SPAN_1H,NULL)==0);
    energy_history_add(NULL,0,NULL);
    energy_history_add(&h,1000,NULL);
    assert(energy_history_view(&h,ENERGY_SPAN_24H,out)==0);

    /* The current slot is the running average of valid samples, shown as "Now". */
    energy_display_data_t d=sample(none,V(1000.0),V(1000.0));
    energy_history_add(&h,1000,&d);
    d=sample(none,V(1000.0),V(3000.0));
    energy_history_add(&h,2000,&d);
    assert(energy_history_view(&h,ENERGY_SPAN_1H,out)==ENERGY_CHART_POINTS);
    assert(is(out[47].grid,2000.0) && is(out[47].house,1000.0) && missing(out[47].pv));
    for(int i=0;i<47;i++)assert(missing(out[i].grid)&&missing(out[i].house)&&missing(out[i].pv));
    /* Stale, invalid, missing and non-finite samples never count. */
    d=sample(stale,invalid,stale);
    energy_history_add(&h,3000,&d);
    d=sample(nan_valid,none,nan_valid);
    energy_history_add(&h,4000,&d);
    assert(energy_history_view(&h,ENERGY_SPAN_1H,out)==ENERGY_CHART_POINTS && is(out[47].grid,2000.0));
    /* Valid zero and negative export are data. */
    d=sample(V(0.0),V(1000.0),V(-1000.0));
    energy_history_add(&h,5000,&d);
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[47].pv,0.0) && is(out[47].grid,1000.0));

    /* A new slot closes the previous one; the 1 h view shows every slot. */
    grid_at(SLOT+5,500.0);
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[46].grid,1000.0) && is(out[46].pv,0.0) && is(out[47].grid,500.0) && missing(out[47].pv));
    /* Slots without samples stay gaps, never zero. */
    grid_at(3*SLOT,700.0);
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[44].grid,1000.0) && is(out[45].grid,500.0) && missing(out[46].grid) && is(out[47].grid,700.0));
    /* A clock that runs backwards is ignored rather than rewriting history. */
    grid_at(2*SLOT,9000.0);
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[47].grid,700.0) && missing(out[46].grid));

    /* Coarser bases average whole groups of slots, always 48 points:
     * 6 h = 6 slots (7.5 min) and 24 h = 24 slots (30 min) per point. */
    energy_history_reset(&h);
    for(uint64_t s=0;s<ENERGY_HISTORY_SLOTS;s++)grid_at(s*SLOT,(double)(s%6==5?600.0:0.0));
    assert(energy_history_view(&h,ENERGY_SPAN_6H,out)==ENERGY_CHART_POINTS);
    for(int i=0;i<48;i++)assert(is(out[i].grid,100.0));
    assert(energy_history_view(&h,ENERGY_SPAN_24H,out)==ENERGY_CHART_POINTS);
    for(int i=0;i<48;i++)assert(is(out[i].grid,100.0));
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[47].grid,600.0) && is(out[46].grid,0.0));
    /* A group averages only its valid slots; a group with none is a gap. */
    energy_history_reset(&h);
    grid_at(0,2400.0);
    grid_at(23*SLOT,1200.0);           /* same 24-slot group as slot 0 */
    energy_history_view(&h,ENERGY_SPAN_24H,out);
    assert(is(out[47].grid,1800.0));
    for(int i=0;i<47;i++)assert(missing(out[i].grid));
    energy_history_view(&h,ENERGY_SPAN_6H,out);
    assert(is(out[47].grid,1200.0) && missing(out[46].grid) && missing(out[45].grid) && is(out[44].grid,2400.0));

    /* The buffer rolls: a slot is visible for exactly 24 h in the 24 h view. */
    energy_history_reset(&h);
    grid_at(0,5000.0);
    grid_at((ENERGY_HISTORY_SLOTS-1)*SLOT,100.0);
    energy_history_view(&h,ENERGY_SPAN_24H,out);
    assert(is(out[0].grid,5000.0) && is(out[47].grid,100.0));
    grid_at(ENERGY_HISTORY_SLOTS*SLOT,100.0);
    energy_history_view(&h,ENERGY_SPAN_24H,out);
    assert(missing(out[0].grid) && is(out[47].grid,100.0));
    /* After a whole day without samples, only the current slot remains. */
    grid_at(60*HOUR,9000.0);
    energy_history_view(&h,ENERGY_SPAN_24H,out);
    assert(is(out[47].grid,9000.0));
    for(int i=0;i<47;i++)assert(missing(out[i].grid));
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    for(int i=0;i<47;i++)assert(missing(out[i].grid));

    /* Phase currents: slot averages kept to 0.1 A, gaps stay gaps. */
    energy_history_reset(&h);
    d=sample(none,none,none);
    d.phase_current[0]=V(10.0); d.phase_current[1]=V(0.0); d.phase_current[2]=V(-1.0);
    energy_history_add(&h,0,&d);
    d.phase_current[0]=V(13.0); d.phase_current[1]=stale; d.phase_current[2]=nan_valid;
    energy_history_add(&h,1000,&d);
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[47].phase[0],11.5) && is(out[47].phase[1],0.0) && missing(out[47].phase[2]));
    for(int i=0;i<47;i++)assert(missing(out[i].phase[0])&&missing(out[i].phase[1]));
    d.phase_current[0]=V(2.04); d.phase_current[1]=none; d.phase_current[2]=V(4000.0);
    energy_history_add(&h,SLOT,&d);
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[46].phase[0],11.5) && is(out[46].phase[1],0.0) && missing(out[46].phase[2]));
    assert(is(out[47].phase[0],2.04) && is(out[47].phase[2],4000.0));
    energy_history_add(&h,2*SLOT,&d);
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[46].phase[0],2.0) && is(out[46].phase[2],3276.7) && missing(out[46].phase[1]));
    /* The 6 h view averages phase currents like powers. */
    energy_history_view(&h,ENERGY_SPAN_6H,out);
    assert(is(out[47].phase[0],(11.5+2.0+2.04)/3.0));
    assert(energy_history_deciamps(NAN)==ENERGY_HISTORY_GAP && energy_history_deciamps(-1e9f)==ENERGY_HISTORY_GAP+1);
    assert(isnan(energy_history_amps(ENERGY_HISTORY_GAP)) && energy_history_amps(125)==12.5);
    return 0;
}
"""


class EnergyHistoryTests(unittest.TestCase):
    def test_rolling_history(self):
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
