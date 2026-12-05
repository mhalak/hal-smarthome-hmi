"""Host tests for HVAC and shared indoor-zone data semantics."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

MAIN=Path(__file__).resolve().parents[3]/"hmi/firmware/components/application/climate_shared"

class HeatingOverviewTests(unittest.TestCase):
    def test_quality_and_zones(self):
        src=r"""
#include <assert.h>
#include "hvac_view_model.h"
#define V(x) {HVAC_VALID,(x)}
int main(void){
    hvac_reading_t r=V(0);
    assert(hvac_reading_valid(r,-100,100));
    assert(!hvac_reading_valid(r,0.01,100));
    r.value=NAN;assert(!hvac_reading_valid(r,-100,100));
    r.value=12;r.state=HVAC_STALE;assert(!hvac_reading_valid(r,-100,100));
    hvac_reading_t modulation=V(100);
    assert(hvac_modulation_valid(modulation,HVAC_MOD_PERCENT));
    modulation.value=101;assert(!hvac_modulation_valid(modulation,HVAC_MOD_PERCENT));
    assert(hvac_modulation_valid(modulation,HVAC_MOD_HZ));
    assert(!hvac_modulation_valid(modulation,HVAC_MOD_UNKNOWN));
    assert(!hvac_cop_valid((hvac_reading_t)V(3),HVAC_COP_UNKNOWN));
    assert(hvac_cop_valid((hvac_reading_t)V(3),HVAC_COP_SYSTEM));
    assert(!hvac_cop_valid((hvac_reading_t)V(0),HVAC_COP_SYSTEM));
    indoor_zone_t zones[]={
       {"a","Living","Ground",V(20)},{"b","Bed","Upper",V(24)},
       {"c","Hall","Ground",{HVAC_STALE,30}},{"a","Duplicate","Ground",V(99)}
    };
    indoor_average_t a=indoor_average(zones,4);
    assert(a.total==3 && a.valid==2 && a.celsius==22);
    a=indoor_average(NULL,0);
    assert(a.total==0 && a.valid==0 && isnan(a.celsius));
    hvac_display_data_t d={0};
    unsigned starts=99;
    assert(!hvac_defrost_count(&d,&starts));
    d.defrost_count_known=true;
    assert(hvac_defrost_count(&d,&starts) && starts==0);
    d.defrost_starts=3;
    assert(hvac_defrost_count(&d,&starts) && starts==3);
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
