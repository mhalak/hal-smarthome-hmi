"""Host tests for the Energy Overview presentation contract and simulator."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
MAIN = ROOT / "hmi/firmware/components/application/energy"

class EnergyOverviewTests(unittest.TestCase):
    def test_presentation_and_simulator(self):
        src = r"""
#include <assert.h>
#include <math.h>
#include <string.h>
#include "energy_view_model.h"
#include "energy_bench_scenarios.h"
int main(void) {
    char text[32];
    energy_display_data_t d = {0};
    energy_format_power(text,sizeof text,d.grid);
    assert(strcmp(text,"-- kW")==0);
    assert(energy_grid_direction(d.grid)==ENERGY_DIR_UNKNOWN);
    d.grid=(energy_display_reading_t){ENERGY_DISPLAY_VALID,0};
    energy_format_power(text,sizeof text,d.grid);
    assert(strcmp(text,"0.00 kW")==0);
    assert(energy_grid_direction(d.grid)==ENERGY_DIR_ZERO);
    d.grid.watts=-1200;
    assert(energy_grid_direction(d.grid)==ENERGY_DIR_EXPORT);
    energy_format_power(text,sizeof text,d.grid);
    assert(strcmp(text,"-1.20 kW")==0);
    d.grid.watts=1200;
    assert(energy_grid_direction(d.grid)==ENERGY_DIR_IMPORT);
    d.grid.watts=NAN;
    assert(energy_grid_direction(d.grid)==ENERGY_DIR_UNKNOWN);
    d.grid.watts=INFINITY;
    assert(!energy_display_valid(d.grid));
    d.grid=(energy_display_reading_t){ENERGY_DISPLAY_STALE,1200};
    assert(!energy_display_valid(d.grid));
    for(unsigned s=0;s<ENERGY_BENCH_SCENARIO_COUNT;s++){
        energy_bench_scenario(s,&d);
        assert(d.simulated);
        assert(d.history_count==ENERGY_HISTORY_HOURS);
        assert(d.history!=NULL);
        assert(energy_history_limit(&d)>=1000);
        unsigned gaps=0;
        for(size_t h=0;h<d.history_count;h++){
            if(!energy_display_valid(d.history[h].grid))gaps++;
        }
        assert(gaps>0);
        if(s==0) assert(energy_grid_direction(d.grid)==ENERGY_DIR_IMPORT);
        if(s==1) assert(energy_grid_direction(d.grid)==ENERGY_DIR_EXPORT);
        if(s==2) assert(energy_grid_direction(d.grid)==ENERGY_DIR_ZERO);
        if(s==3) assert(energy_grid_direction(d.grid)==ENERGY_DIR_UNKNOWN);
    }
    energy_bench_scenario(0,&d);
    assert(d.consumer_count>0);
    size_t before=d.consumer_count;
    energy_bench_scenario(1,&d);
    assert(d.consumer_count!=before);
    energy_bench_scenario(3,&d);
    assert(!energy_display_valid(d.pv));
    assert(!energy_display_valid(d.house));
    assert(d.consumer_count==0);
    d=(energy_display_data_t){0};
    assert(energy_history_limit(&d)==1000);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/"test.c"
            exe=Path(tmp)/("test.exe" if os.name=="nt" else "test")
            p.write_text(src,encoding="utf-8")
            cmd=shlex.split(os.environ.get("CC","cc"))+[
                "-std=c99","-Wall","-Wextra","-Werror","-pedantic",
                "-I",str(MAIN),str(p),str(MAIN/"energy_bench_scenarios.c"),
                "-lm","-o",str(exe)]
            subprocess.run(cmd,check=True)
            subprocess.run([str(exe)],check=True)
