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
static void check_volume_before_age(void){
    water_filter_t f={
        .volume_enabled=true,.time_enabled=true,
        .volume_percent=V(95),.time_percent=V(40),
        .volume_l=V(20900),.volume_limit_l=V(22000),
        .age_days=V(72),.age_limit_days=V(180)
    };
    assert(water_filter_state(&f)==WATER_FILTER_CRITICAL);
    assert(water_remaining(f.volume_l,f.volume_limit_l).value==1100);
    f.volume_l.value=23100;
    f.volume_percent.value=105;
    assert(water_filter_percent(&f)==105);
    assert(water_filter_state(&f)==WATER_FILTER_OVERDUE);
    assert(water_filter_criterion(f.volume_enabled,f.volume_percent)==WATER_FILTER_OVERDUE);
    assert(water_filter_criterion(f.time_enabled,f.time_percent)==WATER_FILTER_NORMAL);
    water_reading_t left=water_remaining(f.volume_l,f.volume_limit_l);
    assert(water_reading_valid(left) && left.value==0);
    assert(water_remaining(f.age_days,f.age_limit_days).value==108);
    /* A higher capacity changes the warning for the same meter reading. */
    f.volume_limit_l.value=26000;
    f.volume_percent.value=88.85;
    assert(water_filter_state(&f)==WATER_FILTER_WARNING);
    assert(water_remaining(f.volume_l,f.volume_limit_l).value==2900);
}
static void check_meter_window(void){
    water_filter_t f={.volume_enabled=true,.time_enabled=true,.volume_limit_l=V(2000),
                      .time_percent=V(54.72)};
    assert(water_filter_state(&f)==WATER_FILTER_NORMAL && water_filter_incomplete(&f));
    water_filter_apply_meter(&f,(water_reading_t){WATER_STALE,10},500);
    water_filter_apply_meter(&f,(water_reading_t)V(NAN),500);
    water_filter_apply_meter(&f,(water_reading_t)V(.4),500);
    assert(!water_reading_valid(f.volume_l));
    water_filter_apply_meter(&f,(water_reading_t)V(.5),500);
    assert(water_reading_valid(f.volume_l) && f.volume_l.value==0 && f.partial_volume);
    assert(water_filter_incomplete(&f) && water_filter_percent(&f)==54.72);
    f.volume_l.state=f.volume_percent.state=WATER_MISSING;
    water_filter_apply_meter(&f,(water_reading_t)V(2.6),500);
    assert(f.volume_l.value==2100 && water_filter_percent(&f)==105);
    assert(water_filter_state(&f)==WATER_FILTER_OVERDUE && water_filter_incomplete(&f));
    f=(water_filter_t){.volume_enabled=true,.volume_l=V(0),.volume_percent=V(0)};
    water_filter_apply_meter(&f,(water_reading_t)V(2.6),500);
    assert(!f.partial_volume && f.volume_l.value==0 && !water_filter_incomplete(&f));
    f=(water_filter_t){.volume_enabled=true};
    water_filter_apply_meter(&f,(water_reading_t)V(2.6),0);
    assert(f.volume_l.value==2600 && water_filter_state(&f)==WATER_FILTER_UNKNOWN);
}
int main(void){
    check_volume_before_age();
    check_meter_window();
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
    assert(water_filter_criterion(true,f.volume_percent)==WATER_FILTER_NORMAL);
    assert(water_filter_criterion(false,(water_reading_t)V(101))==WATER_FILTER_UNKNOWN);
    assert(water_filter_criterion(true,(water_reading_t)V(0))==WATER_FILTER_NORMAL);
    assert(water_filter_criterion(true,(water_reading_t)V(80))==WATER_FILTER_WARNING);
    assert(water_filter_criterion(true,(water_reading_t)V(94.99))==WATER_FILTER_WARNING);
    assert(water_filter_criterion(true,(water_reading_t)V(95))==WATER_FILTER_CRITICAL);
    assert(water_filter_criterion(true,(water_reading_t)V(99.99))==WATER_FILTER_CRITICAL);
    assert(water_filter_criterion(true,(water_reading_t)V(100))==WATER_FILTER_OVERDUE);
    assert(water_filter_criterion(true,(water_reading_t)V(102.22))==WATER_FILTER_OVERDUE);
    assert(water_filter_criterion(true,(water_reading_t)V(NAN))==WATER_FILTER_UNKNOWN);
    water_reading_t limit=V(200), used=V(0);
    assert(water_remaining(used,limit).value==200);
    used.value=205;
    assert(water_remaining(used,limit).value==0 && water_reading_valid(water_remaining(used,limit)));
    used.state=WATER_STALE;
    assert(!water_reading_valid(water_remaining(used,limit)));
    assert(!water_reading_valid(water_remaining(limit,f.volume_limit_l)));
    assert(water_filter_state(&f)==WATER_FILTER_NORMAL);
    f.volume_percent.value=80;assert(water_filter_state(&f)==WATER_FILTER_WARNING);
    f.volume_percent.value=94.9;assert(water_filter_state(&f)==WATER_FILTER_WARNING);
    f.volume_percent.value=95;assert(water_filter_state(&f)==WATER_FILTER_CRITICAL);
    f.volume_percent.value=100;assert(water_filter_state(&f)==WATER_FILTER_OVERDUE);
    f.volume_percent.value=120;assert(water_filter_state(&f)==WATER_FILTER_OVERDUE);
    f.volume_percent.value=30;f.time_enabled=true;
    assert(water_filter_state(&f)==WATER_FILTER_NORMAL && water_filter_incomplete(&f));
    f.time_percent=(water_reading_t)V(96);
    assert(water_filter_state(&f)==WATER_FILTER_CRITICAL);
    f.volume_percent.state=WATER_STALE;
    assert(water_filter_criterion(true,f.volume_percent)==WATER_FILTER_UNKNOWN);
    assert(water_filter_criterion(true,f.time_percent)==WATER_FILTER_CRITICAL);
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
    assert(water_path(WATER_RELAY_OFF,zero)==WATER_ISOLATED);
    assert(water_path(WATER_RELAY_OFF,flow)==WATER_CONFLICT);
    flow.state=WATER_STALE;
    assert(water_path(WATER_RELAY_OFF,flow)==WATER_ISOLATED);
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
