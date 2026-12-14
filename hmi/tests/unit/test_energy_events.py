"""Host tests for Energy quality intervals, persistence and chart grouping."""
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
#include "energy_events.h"
int main(void){
    static energy_events_t e,restored;
    static uint8_t bytes[EVENT_BYTES];
    energy_display_data_t d={0};
    energy_events_sample(&e,10,&d);
    d.grid.state=ENERGY_DISPLAY_VALID;
    energy_events_sample(&e,11,&d);
    assert(!e.count);
    d.grid.state=ENERGY_DISPLAY_STALE;
    energy_events_sample(&e,12,&d);
    energy_events_sample(&e,13,&d);
    assert(e.count==1 && !e.rows[0].end);
    d.grid.state=ENERGY_DISPLAY_INVALID;
    energy_events_sample(&e,14,&d);
    d.grid.state=ENERGY_DISPLAY_VALID;
    energy_events_sample(&e,15,&d);
    assert(e.count==2 && !e.rows[0].recovered && e.rows[1].recovered);
    assert(e.rows[0].end==14 && e.rows[1].end==15);
    energy_events_shift(&e,100);
    assert(e.rows[0].start==112 && e.rows[1].end==115);
    d.house.state=ENERGY_DISPLAY_STALE;
    energy_events_sample(&e,116,&d);
    energy_events_save(&e,120,bytes);
    energy_events_load(&restored,130,bytes);
    assert(restored.count==3 && restored.rows[2].end==120 && !restored.rows[2].recovered);
    energy_overlay_t o;
    energy_overlay_build(&o,&restored,130,3600,7);
    assert(o.count==1 && o.marks[0].status==ENERGY_DISPLAY_INVALID);
    assert(o.mask[718]==2 && energy_event_x(0,4000,3600)==-1);
    restored.rows[0].end=600; restored.rows[0].recovered=1;
    energy_overlay_build(&o,&restored,600,3600,4);
    assert(o.count==2 && o.marks[1].recovery);
    bytes[1]^=1;
    energy_events_load(&restored,140,bytes);
    assert(restored.count==3);
    for(unsigned i=0;i<500;i++){
        d.grid.state=i%2?ENERGY_DISPLAY_VALID:ENERGY_DISPLAY_INVALID;
        energy_events_sample(&e,200+i,&d);
    }
    assert(e.count==EVENT_CAP && e.rows[0].start==116);
    return 0;
}
"""
class Events(unittest.TestCase):
    def test_events(self):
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
