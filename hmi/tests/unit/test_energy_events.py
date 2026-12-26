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

static void test_optional_phase_outages(void){
    energy_events_t e={0},restored={0};
    energy_display_data_t d={0};
    energy_overlay_t o;
    uint8_t bytes[EVENT_BYTES];
    const energy_display_reading_t none={ENERGY_DISPLAY_MISSING,NAN};
    const energy_display_reading_t stale={ENERGY_DISPLAY_STALE,NAN};
    const energy_display_reading_t zero={ENERGY_DISPLAY_VALID,0};
    /* A disconnect can mark omitted optional fields stale along with real
     * measurements. Neither it nor a first measurement implies a recovery. */
    energy_events_sample(&e,1,&d);
    for(size_t p=0;p<3;p++)d.phase_current[p]=stale;
    energy_events_sample(&e,2,&d);
    energy_events_sample(&e,3,&d);
    assert(!e.count);
    d.phase_current[0]=zero;
    d.phase_current[1]=(energy_display_reading_t){ENERGY_DISPLAY_VALID,2.5};
    d.phase_current[2]=none;
    energy_events_sample(&e,4,&d);
    assert(!e.count);
    /* L2 explicitly disappears before the disconnect. Only L1 and House
     * had measurements to lose. A real 0 A must count as measured. */
    d.phase_current[1]=none;
    d.house=zero;
    energy_events_sample(&e,5,&d);
    d.house=stale;
    for(size_t p=0;p<3;p++)d.phase_current[p]=stale;
    energy_events_sample(&e,10,&d);
    energy_events_sample(&e,20,&d);
    assert(e.count==2 && e.rows[0].source==1 && e.rows[1].source==3);
    energy_overlay_build(&o,&e,100,3600,56);
    assert(o.count==1 && o.mask[EVENT_WIDTH]==8 && o.shade[EVENT_WIDTH]);
    d.house=zero;
    d.phase_current[0]=zero;
    d.phase_current[1]=zero;
    d.phase_current[2]=none;
    energy_events_sample(&e,80,&d);
    assert(e.count==2 && e.rows[1].end==80 && e.rows[1].recovered);
    energy_overlay_build(&o,&e,100,3600,56);
    assert(o.count==2 && o.marks[1].recovery && !o.mask[EVENT_WIDTH]);
    /* A checkpoint carries past events, not a live meter binding. */
    energy_events_save(&e,90,bytes);
    energy_events_load(&restored,100,bytes);
    d.phase_current[0]=stale;
    d.phase_current[1]=stale;
    energy_events_sample(&restored,101,&d);
    assert(restored.count==2);
    energy_events_sample(&e,101,&d);
    assert(e.count==4);
    d.phase_current[0]=none;
    d.phase_current[1]=zero;
    d.phase_current[2]=(energy_display_reading_t){ENERGY_DISPLAY_INVALID,NAN};
    energy_events_sample(&e,110,&d);
    assert(e.count==5 && e.rows[2].end==110 && !e.rows[2].recovered);
    assert(e.rows[3].recovered && e.rows[4].source==5 && e.rows[4].status==ENERGY_DISPLAY_INVALID);
    d.phase_current[0]=stale;
    d.phase_current[2]=zero;
    energy_events_sample(&e,120,&d);
    assert(e.count==5 && e.rows[4].recovered);
    d.phase_current[0]=(energy_display_reading_t){ENERGY_DISPLAY_VALID,-0.5};
    energy_events_sample(&e,130,&d);
    d.phase_current[0]=(energy_display_reading_t){ENERGY_DISPLAY_VALID,NAN};
    energy_events_sample(&e,140,&d);
    assert(e.count==6 && !e.rows[5].end && e.rows[5].status==ENERGY_DISPLAY_INVALID);
    d.phase_current[0]=stale;
    energy_events_sample(&e,150,&d);
    assert(e.count==6 && e.rows[5].end==150 && !e.rows[5].recovered);
}

static void test_chart_edges(void){
    energy_overlay_t o;
    energy_events_t e={.rows={{1700,1745,1,ENERGY_DISPLAY_STALE,1}},.count=1};
    /* A 45 s outage is nine pixels wide, less than one label group. */
    energy_overlay_build(&o,&e,3600,3600,2);
    assert(o.count==2 && !o.marks[0].recovery && o.marks[1].recovery);
    assert(o.marks[0].x==340 && o.marks[1].x==349);
    assert(o.marks[0].label_x+EVENT_LABEL_W<340 && o.marks[1].label_x>349);
    assert(o.shade[339]==0 && o.shade[340] && o.shade[348] && !o.shade[349]);
    assert(o.mask[348]==2 && !o.mask[349]);
    /* Recovery at Now cannot put the green caption beyond the right edge. */
    e.rows[0]=(energy_event_t){3555,3600,1,ENERGY_DISPLAY_STALE,1};
    energy_overlay_build(&o,&e,3600,3600,2);
    assert(o.count==2 && o.marks[1].recovery && o.marks[1].x==EVENT_WIDTH);
    assert(o.marks[0].label_x+EVENT_LABEL_W<=o.marks[1].label_x);
    assert(o.marks[1].label_x+EVENT_LABEL_W<=EVENT_WIDTH && !o.mask[EVENT_WIDTH]);
    energy_overlay_build(&o,&e,3600,86400,2);
    assert(o.count==1 && o.marks[0].recovery && o.marks[0].x==EVENT_WIDTH);
    e.rows[0].end=0;
    e.rows[0].recovered=0;
    energy_overlay_build(&o,&e,3600,3600,2);
    assert(o.count==1 && !o.marks[0].recovery && o.shade[EVENT_WIDTH]);
    e.rows[0]=(energy_event_t){100,1000,1,ENERGY_DISPLAY_STALE,1};
    energy_overlay_build(&o,&e,4500,3600,2);
    assert(o.shade[0] && !o.shade[20] && o.count==1 && o.marks[0].recovery);
    energy_overlay_build(&o,&e,4500,3600,4);
    assert(!o.count && !o.shade[0]);
    /* A persisted interruption with no observed recovery has no ONLINE edge. */
    e.rows[0]=(energy_event_t){300,900,1,ENERGY_DISPLAY_STALE,0};
    energy_overlay_build(&o,&e,3600,3600,2);
    assert(o.count==1 && !o.marks[0].recovery && !o.shade[181]);
    e.count=0;
    for(unsigned i=0;i<EVENT_CAP;i++)
        energy_events_append(&e,(energy_event_t){15*i,15*i+10,1,ENERGY_DISPLAY_STALE,1});
    energy_overlay_build(&o,&e,3600,3600,2);
    assert(o.count<=EVENT_MARKS && (o.edge[3*(EVENT_CAP-1)+2]&EVENT_RETURN));
    for(size_t i=0;i<o.count;i++){
        assert(o.marks[i].label_x>=0 && o.marks[i].label_x+EVENT_LABEL_W<=EVENT_WIDTH);
        if(i)assert(o.marks[i-1].label_x+EVENT_LABEL_W<=o.marks[i].label_x);
    }
}

int main(void){
    test_optional_phase_outages();
    test_chart_edges();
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
