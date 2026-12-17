"""Host tests for the Water view model."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

MAIN=Path(__file__).resolve().parents[3]/"hmi/firmware/components/application/water"

class WaterOverviewTests(unittest.TestCase):
    def test_water_states(self):
        src=r"""
#include <assert.h>
#include "water_view_model.h"
#define V(x) {WATER_VALID,(x)}
int main(void){
    water_reading_t r=V(0);
    assert(water_reading_valid(r));
    r.value=-1;assert(!water_reading_valid(r));
    r.value=NAN;assert(!water_reading_valid(r));
    r.value=1;r.state=WATER_STALE;assert(!water_reading_valid(r));
    water_leak_t leaks[]={{"A",WATER_DRY},{"B",WATER_LEAK_UNKNOWN},{"C",WATER_WET}};
    assert(water_leak_summary(leaks,3)==WATER_WET);
    assert(water_leak_summary(leaks,2)==WATER_LEAK_UNKNOWN);
    assert(water_leak_summary(leaks,1)==WATER_DRY);
    assert(water_leak_summary(NULL,0)==WATER_LEAK_UNKNOWN);
    water_filter_t f={.volume_enabled=true,.volume_percent=V(79.9)};
    assert(water_filter_state(&f)==WATER_FILTER_NORMAL);
    f.volume_percent.value=80;assert(water_filter_state(&f)==WATER_FILTER_WARNING);
    f.volume_percent.value=94.9;assert(water_filter_state(&f)==WATER_FILTER_WARNING);
    f.volume_percent.value=95;assert(water_filter_state(&f)==WATER_FILTER_CRITICAL);
    f.volume_percent.value=100;assert(water_filter_state(&f)==WATER_FILTER_OVERDUE);
    f.volume_percent.value=120;assert(water_filter_state(&f)==WATER_FILTER_OVERDUE);
    f.volume_percent.value=30;f.time_enabled=true;
    assert(water_filter_state(&f)==WATER_FILTER_UNKNOWN);
    f.time_percent=(water_reading_t)V(96);
    assert(water_filter_state(&f)==WATER_FILTER_CRITICAL);
    f.volume_percent.state=WATER_STALE;
    assert(water_filter_state(&f)==WATER_FILTER_CRITICAL);
    assert(water_filter_incomplete(&f));
    f.time_enabled=false;f.volume_enabled=false;
    assert(water_filter_state(&f)==WATER_FILTER_UNKNOWN);
    assert(water_valve_feedback(WATER_VALVE_COMMAND_OPEN)==false);
    assert(water_valve_feedback(WATER_VALVE_OPEN)==true);
    water_reading_t zero=V(0),flow=V(1);
    assert(water_path(WATER_VALVE_OPEN,zero)==WATER_IDLE);
    assert(water_path(WATER_VALVE_UNKNOWN,zero)==WATER_IDLE);
    assert(water_path(WATER_VALVE_COMMAND_CLOSED,zero)==WATER_IDLE);
    assert(water_path(WATER_VALVE_CLOSED,zero)==WATER_ISOLATED);
    assert(water_path(WATER_VALVE_CLOSED,flow)==WATER_CONFLICT);
    assert(water_path(WATER_VALVE_OPEN,flow)==WATER_FLOWING);
    flow.state=WATER_STALE;
    assert(water_path(WATER_VALVE_UNKNOWN,flow)==WATER_IDLE);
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
