"""Host checks for consumer breakdown: do not normalize unknown or overlapping loads."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[3]
MAIN=ROOT/"hmi/firmware/components/application/energy"

class ConsumerBreakdownTests(unittest.TestCase):
    def test_breakdown(self):
        src=r"""
#include <assert.h>
#include "energy_consumer_breakdown.h"
#define V(w) {ENERGY_DISPLAY_VALID,(w)}
int main(void){
    energy_display_consumer_t c[]={
        {"Heat pump",V(1000)}, {"EV charger",V(500)}, {"Ventilation",{0,0}}
    };
    energy_display_data_t d={
        .house=V(2000),.consumers=c,.consumer_count=3
    };
    assert(!energy_breakdown_available(&d));
    d.consumer_boundaries_verified=true;
    assert(energy_breakdown_available(&d));
    assert(energy_consumer_percent(&d,0)==50);
    assert(energy_consumer_percent(&d,1)==25);
    assert(energy_consumer_percent(&d,2)==-1);
    assert(energy_consumer_percent(&d,3)==-1);
    assert(energy_consumer_color("Heat pump")==energy_consumer_color("Heat pump"));
    assert(energy_consumer_color(NULL)==energy_consumer_color(NULL));
    c[2].power=(energy_display_reading_t)V(1000);
    assert(!energy_breakdown_available(&d));
    assert(energy_consumer_percent(&d,0)==-1);
    c[2].power=(energy_display_reading_t)V(-1);
    assert(!energy_breakdown_available(&d));
    c[2].power=(energy_display_reading_t)V(0);
    assert(energy_breakdown_available(&d));
    assert(energy_consumer_percent(&d,2)==0);
    d.house.watts=0;
    assert(!energy_breakdown_available(&d));
    d.house.watts=2000;
    d.house.state=ENERGY_DISPLAY_STALE;
    assert(!energy_breakdown_available(&d));
    d.house.state=ENERGY_DISPLAY_VALID;
    d.consumers=NULL;
    assert(!energy_breakdown_available(&d));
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
