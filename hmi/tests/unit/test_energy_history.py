"""Host tests for the on-device 24-hour energy history (live chart source)."""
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
#define V(w) {ENERGY_DISPLAY_VALID,(w)}
#define HOUR UINT64_C(3600000)
static energy_display_data_t sample(energy_display_reading_t pv,energy_display_reading_t house,
                                    energy_display_reading_t grid)
{
    energy_display_data_t d={0};
    d.pv=pv; d.house=house; d.grid=grid;
    return d;
}
static bool missing(energy_display_reading_t r){ return r.state==ENERGY_DISPLAY_MISSING; }
static bool is(energy_display_reading_t r,double w){ return r.state==ENERGY_DISPLAY_VALID&&fabs(r.watts-w)<1e-9; }
int main(void){
    const energy_display_reading_t none={ENERGY_DISPLAY_MISSING,NAN},
        stale={ENERGY_DISPLAY_STALE,5000.0},invalid={ENERGY_DISPLAY_INVALID,5000.0},
        nan_valid={ENERGY_DISPLAY_VALID,NAN};
    energy_history_t h;
    energy_display_hour_t out[ENERGY_HISTORY_HOURS];
    energy_history_reset(&h);
    /* Nothing recorded yet: no history at all. */
    assert(energy_history_view(&h,out)==0);
    assert(energy_history_view(NULL,out)==0 && energy_history_view(&h,NULL)==0);
    energy_history_add(NULL,0,NULL);
    energy_history_add(&h,1000,NULL);
    assert(energy_history_view(&h,out)==0);

    /* The current hour is the running average of valid samples, shown as "Now". */
    energy_display_data_t d=sample(none,(energy_display_reading_t)V(1000.0),(energy_display_reading_t)V(1000.0));
    energy_history_add(&h,1000,&d);
    d=sample(none,(energy_display_reading_t)V(1000.0),(energy_display_reading_t)V(3000.0));
    energy_history_add(&h,2000,&d);
    assert(energy_history_view(&h,out)==ENERGY_HISTORY_HOURS);
    assert(is(out[23].grid,2000.0) && is(out[23].house,1000.0) && missing(out[23].pv));
    for(int i=0;i<23;i++)assert(missing(out[i].grid)&&missing(out[i].house)&&missing(out[i].pv));
    /* Stale, invalid, missing and non-finite samples never count. */
    d=sample(stale,invalid,stale);
    energy_history_add(&h,3000,&d);
    d=sample(nan_valid,none,nan_valid);
    energy_history_add(&h,4000,&d);
    assert(energy_history_view(&h,out)==ENERGY_HISTORY_HOURS && is(out[23].grid,2000.0));
    /* Valid zero and negative export are data. */
    d=sample((energy_display_reading_t)V(0.0),(energy_display_reading_t)V(1000.0),(energy_display_reading_t)V(-1000.0));
    energy_history_add(&h,5000,&d);
    energy_history_view(&h,out);
    assert(is(out[23].pv,0.0) && is(out[23].grid,1000.0));

    /* A new hour closes the previous one. */
    d=sample(none,(energy_display_reading_t)V(500.0),(energy_display_reading_t)V(500.0));
    energy_history_add(&h,HOUR+5,&d);
    energy_history_view(&h,out);
    assert(is(out[22].grid,1000.0) && is(out[22].house,1000.0) && is(out[22].pv,0.0));
    assert(is(out[23].grid,500.0) && missing(out[23].pv));
    /* Hours without samples stay gaps, never zero. */
    energy_history_add(&h,3*HOUR,&d);
    energy_history_view(&h,out);
    assert(is(out[20].grid,1000.0) && is(out[21].grid,500.0) && missing(out[22].grid) && is(out[23].grid,500.0));
    /* A clock that runs backwards is ignored rather than rewriting history. */
    d=sample(none,(energy_display_reading_t)V(9000.0),(energy_display_reading_t)V(9000.0));
    energy_history_add(&h,2*HOUR,&d);
    energy_history_view(&h,out);
    assert(is(out[23].grid,500.0) && missing(out[22].grid));
    /* After a whole day without samples, only the current hour remains. */
    energy_history_add(&h,40*HOUR,&d);
    energy_history_view(&h,out);
    assert(is(out[23].grid,9000.0));
    for(int i=0;i<23;i++)assert(missing(out[i].grid));
    /* Exactly 24 hours later the closed hour has scrolled out. */
    energy_history_add(&h,64*HOUR,&d);
    energy_history_view(&h,out);
    assert(is(out[23].grid,9000.0) && missing(out[0].grid));
    energy_history_add(&h,65*HOUR,&d);
    energy_history_view(&h,out);
    assert(is(out[22].grid,9000.0) && is(out[23].grid,9000.0));
    return 0;
}
"""


class EnergyHistoryTests(unittest.TestCase):
    def test_hourly_history(self):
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
