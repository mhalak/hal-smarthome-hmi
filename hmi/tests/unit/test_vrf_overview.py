"""Host tests for the VRF presentation contract."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

MAIN=Path(__file__).resolve().parents[3]/"hmi/firmware/components/application/vrf"

class VrfOverviewTests(unittest.TestCase):
    def test_inventory_and_efficiency(self):
        src=r"""
#include <assert.h>
#include "vrf_view_model.h"
#define V(x) {HVAC_VALID,(x)}
int main(void){
    vrf_unit_t u[11]={0};
    for(size_t i=0;i<11;i++){
        u[i].state=VRF_OFF;u[i].quality=HVAC_VALID;
    }
    u[0].state=VRF_HEATING;
    u[1].state=VRF_COOLING;
    u[2].state=VRF_IDLE;
    u[3].quality=HVAC_STALE;
    u[4].quality=HVAC_UNSUPPORTED;
    u[10].state=VRF_FAULT;
    vrf_summary_t s=vrf_summary(u,11);
    assert(s.total==11 && s.available==9 && s.active==2 && s.faults==1);
    assert(vrf_effective_state(&u[3])==VRF_UNKNOWN);
    assert(vrf_effective_state(&u[5])==VRF_OFF);
    u[10].quality=HVAC_MISSING;
    s=vrf_summary(u,11);
    assert(s.faults==0 && s.available==8);
    assert(vrf_summary(NULL,11).total==0);
    size_t index=99;
    u[0].id="unit_a";u[10].id="unit_b";
    assert(vrf_find_unit(u,11,"unit_b",&index) && index==10);
    assert(!vrf_find_unit(u,11,"missing",&index));
    assert(!vrf_find_unit(u,11,"",&index));
    assert(!vrf_find_unit(NULL,11,"unit_a",&index));
    u[1].id="unit_b";
    assert(!vrf_find_unit(u,11,"unit_b",&index));
    vrf_display_data_t d={.system_state=VRF_HEATING,.system_quality=HVAC_VALID,
        .efficiency=V(3.2),.efficiency_kind=VRF_EFF_HEATING_COP};
    assert(vrf_efficiency_valid(&d));
    d.system_state=VRF_COOLING;assert(!vrf_efficiency_valid(&d));
    d.efficiency_kind=VRF_EFF_COOLING_EER_WW;assert(vrf_efficiency_valid(&d));
    d.efficiency.value=0;assert(!vrf_efficiency_valid(&d));
    d.efficiency.value=3;d.system_quality=HVAC_STALE;assert(!vrf_efficiency_valid(&d));
    d.system_quality=HVAC_VALID;d.efficiency_kind=VRF_EFF_UNKNOWN;assert(!vrf_efficiency_valid(&d));
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/"test.c"
            exe=Path(tmp)/("test.exe" if os.name=="nt" else "test")
            p.write_text(src,encoding="utf-8")
            cmd=shlex.split(os.environ.get("CC","cc"))+[
                "-std=c99","-Wall","-Wextra","-Werror","-pedantic",
                "-I",str(MAIN),"-I",str(MAIN.parent/"climate_shared"),str(p),"-lm","-o",str(exe)]
            subprocess.run(cmd,check=True)
            subprocess.run([str(exe)],check=True)
