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

static void test_restore_with_live_events(void){
    static uint8_t bytes[EVENT_BYTES];
    energy_events_t saved={0},live={0};
    for(unsigned i=0;i<EVENT_CAP;i++)
        energy_events_append(&saved,(energy_event_t){2*i,2*i+1,2,ENERGY_DISPLAY_STALE,1});
    /* A fault was still open at the checkpoint. */
    saved.rows[EVENT_CAP-1].end=0;
    saved.rows[EVENT_CAP-1].recovered=0;
    energy_events_save(&saved,1000,bytes);
    energy_events_append(&live,(energy_event_t){1100,1110,0,ENERGY_DISPLAY_INVALID,1});
    energy_events_append(&live,(energy_event_t){1150,0,1,ENERGY_DISPLAY_STALE,0});
    energy_events_t merged=live;
    energy_events_load(&merged,1200,bytes);
    assert(merged.count==EVENT_CAP);
    /* The grid outage ends at the checkpoint. Do not shade the reboot gap. */
    energy_overlay_t overlay;
    energy_overlay_build(&overlay,&merged,1200,3600,1u<<2);
    assert(overlay.mask[energy_event_x(900,1200,3600)]==(1u<<2));
    assert(!overlay.mask[energy_event_x(1050,1200,3600)]);
    for(unsigned i=0;i<EVENT_CAP-2;i++)assert(merged.rows[i].start==2*(i+2));
    assert(merged.rows[EVENT_CAP-3].end==1000 && !merged.rows[EVENT_CAP-3].recovered);
    assert(merged.rows[EVENT_CAP-2].start==1100 && merged.rows[EVENT_CAP-2].recovered);
    energy_display_data_t d={0};
    d.house.state=ENERGY_DISPLAY_STALE;
    energy_events_sample(&merged,1201,&d);
    assert(merged.rows[EVENT_CAP-1].start==1150 && !merged.rows[EVENT_CAP-1].end);
    d.house.state=ENERGY_DISPLAY_VALID;
    energy_events_sample(&merged,1202,&d);
    assert(merged.rows[EVENT_CAP-1].end==1202 && merged.rows[EVENT_CAP-1].recovered);

    /* On the next boot retain the recovery and the new, unrelated outage. */
    energy_events_save(&merged,1210,bytes);
    energy_events_t next={0};
    energy_events_append(&next,(energy_event_t){1250,0,2,ENERGY_DISPLAY_INVALID,0});
    energy_events_load(&next,1260,bytes);
    assert(next.count==EVENT_CAP && next.rows[0].start==6);
    assert(next.rows[EVENT_CAP-2].start==1150 && next.rows[EVENT_CAP-2].end==1202);
    assert(next.rows[EVENT_CAP-2].recovered && !next.rows[EVENT_CAP-1].end);
    assert(next.rows[EVENT_CAP-1].start==1250 && next.rows[EVENT_CAP-1].source==2);

    /* A rejected recent row must not consume space or displace a valid one. */
    saved.rows[EVENT_CAP-2].source=6;
    energy_events_save(&saved,1000,bytes);
    energy_events_load(&live,1200,bytes);
    assert(live.count==EVENT_CAP && live.rows[0].start==2);
    assert(live.rows[EVENT_CAP-4].start==2*(EVENT_CAP-3));
    assert(live.rows[EVENT_CAP-3].start==2*(EVENT_CAP-1));
    assert(live.rows[EVENT_CAP-1].start==1150 && !live.rows[EVENT_CAP-1].end);

    /* With fewer valid rows than free slots, close gaps before the live rows. */
    live.count=0;
    energy_events_append(&live,(energy_event_t){1150,0,1,ENERGY_DISPLAY_STALE,0});
    saved.count=3;
    saved.rows[1].end=1300;
    energy_events_save(&saved,1000,bytes);
    energy_events_load(&live,1200,bytes);
    assert(live.count==3 && live.rows[0].start==0 && live.rows[1].start==4);
    assert(live.rows[2].start==1150 && !live.rows[2].end);
}

int main(void){
    test_restore_with_live_events();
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
