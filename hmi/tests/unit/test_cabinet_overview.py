"""Portable cabinet inventory/search and measurement boundary tests."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

MAIN=Path(__file__).resolve().parents[3]/"hmi/firmware/components/application/cabinet"

class CabinetOverviewTests(unittest.TestCase):
    def test_inventory_and_search(self):
        src=r"""
#include <assert.h>
#include "cabinet_view_model.h"
#define V(x) {CAB_VALID,(x)}
int main(void){
    const cab_asset_t a[]={
        {"p","L1",NULL,NULL,CAB_PHASE},
        {"f","FID 1",NULL,NULL,CAB_RCD},
        {"b","B 2",NULL,NULL,CAB_BREAKER},
        {"r","R150","relay 150",NULL,CAB_RELAY},
        {"m","M 1","meter","Shared kitchen branch",CAB_METER},
        {"l","X150","coffee","Kitchen",CAB_LOAD},
        {"l2","X150A","kettle","Kitchen",CAB_LOAD},
        {"ct","M 2",NULL,"Garage branch",CAB_METER},
        {"l3","X 2",NULL,"Garage",CAB_LOAD},
    };
    const cab_step_t path[]={{"p",CAB_PHASE,CAB_CONFIRMED},{"f",CAB_RCD,CAB_CONFIRMED},
        {"b",CAB_BREAKER,CAB_CONFIRMED},{"m",CAB_METER,CAB_CONFIRMED},
        {"r",CAB_RELAY,CAB_CONFIRMED},{"l",CAB_LOAD,CAB_CONFIRMED}};
    const cab_step_t path2[]={{"b",CAB_BREAKER,CAB_CONFIRMED},{"m",CAB_METER,CAB_CONFIRMED},
        {"r",CAB_RELAY,CAB_CONFIRMED},{"l2",CAB_LOAD,CAB_CONFIRMED}};
    const cab_step_t path3[]={{NULL,CAB_PHASE,CAB_UNKNOWN},{NULL,CAB_RELAY,CAB_ABSENT},
        {"l3",CAB_LOAD,CAB_UNVERIFIED}};
    const cab_meter_link_t ct[]={{"ct","l3",CAB_UNVERIFIED}};
    const cab_branch_t branches[]={{"one",path,6,NULL,0,CAB_CONFIRMED},
        {"two",path2,4,NULL,0,CAB_CONFIRMED},{"three",path3,3,ct,1,CAB_UNVERIFIED}};
    cab_inventory_t inv={"revision",CAB_CONFIRMED,a,9,branches,3};
    assert(cab_inventory_valid(&inv));
    assert(cab_find(&inv,"r")==&a[3]);
    assert(!cab_find(&inv,"R"));
    assert(cab_match(&a[5],"x150",CAB_ANY)==2);
    assert(cab_match(&a[6],"x150",CAB_ANY)==1);
    assert(cab_match(&a[5],"coffee",CAB_LOAD)==2);
    assert(cab_match(&a[5],"kitch",CAB_ANY)==1);
    assert(!cab_match(&a[5],"coffee",CAB_RELAY));
    assert(cab_match(&a[5],"",CAB_ANY)==1);
    assert(cab_branch_contains(&branches[0],"r"));
    assert(cab_branch_contains(&branches[1],"r"));
    assert(!cab_branch_contains(&branches[2],"r"));
    assert(cab_branch_contains(&branches[2],"ct"));
    assert(cab_branch_has_ct(&branches[2],"ct"));
    assert(!cab_branch_has_ct(&branches[0],"m"));
    assert(cab_meter_branch_count(&inv,"m")==2);
    assert(cab_meter_branch_count(&inv,"ct")==1);
    cab_inventory_t invalid=inv;
    invalid.asset_count=8;assert(!cab_inventory_valid(&invalid));
    cab_asset_t duplicate[9];memcpy(duplicate,a,sizeof duplicate);
    duplicate[8].id="r";invalid=inv;invalid.assets=duplicate;
    assert(!cab_inventory_valid(&invalid));
    cab_step_t bad[]={{NULL,CAB_RELAY,CAB_CONFIRMED}};
    cab_branch_t broken={"bad",bad,1,NULL,0,CAB_CONFIRMED};
    invalid=inv;invalid.branches=&broken;invalid.branch_count=1;
    assert(!cab_inventory_valid(&invalid));
    cab_step_t wrong[]={{"r",CAB_BREAKER,CAB_CONFIRMED}};
    broken.steps=wrong;assert(!cab_inventory_valid(&invalid));
    cab_step_t bad_absent[]={{"r",CAB_RELAY,CAB_ABSENT}};
    broken.steps=bad_absent;assert(!cab_inventory_valid(&invalid));
    cab_step_t repeat[]={{"r",CAB_RELAY,CAB_CONFIRMED},{"r",CAB_RELAY,CAB_CONFIRMED}};
    broken.steps=repeat;broken.step_count=2;assert(!cab_inventory_valid(&invalid));
    cab_reading_t zero=V(0);
    assert(cab_reading_valid(zero,0,100));
    assert(!cab_reading_valid((cab_reading_t){CAB_STALE,0},0,100));
    assert(!cab_reading_valid((cab_reading_t){CAB_VALID,NAN},0,100));
    assert(!cab_reading_valid((cab_reading_t){CAB_VALID,-1},0,100));
    cab_asset_live_t live[]={{.id="m",.power=V(0)},{.id="r",.relay_quality=CAB_STALE,.relay_on=true}};
    cab_display_data_t d={.inventory=&inv,.live=live,.live_count=2};
    assert(cab_live_find(&d,"m")==&live[0]);
    assert(!cab_live_find(&d,"unknown"));
    assert(!cab_relay_known(&live[1]));
    live[1].relay_quality=CAB_VALID;assert(cab_relay_known(&live[1]));
    live[1].id="m";assert(!cab_live_find(&d,"m"));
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
