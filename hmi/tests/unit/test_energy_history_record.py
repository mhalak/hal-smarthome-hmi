"""Host tests for the saved energy history record (chart survives a restart)."""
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
#include <math.h>
#include <stdio.h>
#include "energy_history_record.h"
#define V(w) ((energy_display_reading_t){ENERGY_DISPLAY_VALID,(w)})
#define SLOT UINT64_C(75000)
static const energy_display_reading_t none={ENERGY_DISPLAY_MISSING,NAN};
static bool missing(energy_display_reading_t r){ return r.state==ENERGY_DISPLAY_MISSING; }
static bool is(energy_display_reading_t r,double w){ return r.state==ENERGY_DISPLAY_VALID&&fabs(r.watts-w)<1e-3; }
static energy_history_t h,g;
static energy_display_hour_t out[ENERGY_CHART_POINTS];
static uint8_t rec[ENERGY_HISTORY_RECORD_BYTES+8],copy[ENERGY_HISTORY_RECORD_BYTES+8];
static void at(energy_history_t *x,uint64_t slot,double grid,double amps){
    energy_display_data_t d={0};
    d.pv=none; d.house=V(100.0); d.grid=V(grid);
    d.phase_current[0]=V(amps); d.phase_current[1]=none; d.phase_current[2]=(energy_display_reading_t){ENERGY_DISPLAY_VALID,-1.0};
    energy_history_add(x,slot*SLOT+10,&d);
}
static void view_1h(energy_history_t *x){ assert(energy_history_view(x,ENERGY_SPAN_1H,out)==ENERGY_CHART_POINTS); }
int main(void){
    /* Two checkpoints 12 slots apart should change only the new rows.
     * Exercise both the RAM ring and the on-flash ring wrap points. */
    energy_history_reset(&h);
    for(unsigned i=0;i<2300;i++)at(&h,i,(double)i,2.0);
    assert(energy_history_encode(&h,rec,sizeof rec)==ENERGY_HISTORY_RECORD_BYTES);
    for(unsigned i=2300;i<2312;i++)at(&h,i,(double)i,2.0);
    assert(energy_history_encode(&h,copy,sizeof copy)==ENERGY_HISTORY_RECORD_BYTES);
    unsigned changed=0;
    for(size_t i=68;i<ENERGY_HISTORY_RECORD_BYTES-4;i+=18)
        changed+=memcmp(rec+i,copy+i,18)!=0;
    assert(changed==12);
    energy_history_reset(&g);
    energy_history_rebase(&g,2311);
    assert(energy_history_restore(&g,copy,ENERGY_HISTORY_RECORD_BYTES));
    view_1h(&g);
    for(unsigned i=0;i<48;i++)assert(is(out[i].grid,2264+i));

    /* Independent v1 fixture: chronological rows ending with a signed reading. */
    memset(rec,0,sizeof rec);
    uint8_t *p=energy_history_put(rec,0x31524845,4);
    p=energy_history_put(p,1,2);
    p=energy_history_put(p,1152,2);
    p=energy_history_put(p,75000,4);
    energy_history_put(p,2311,8);
    energy_history_put_f32(rec+ENERGY_HISTORY_RECORD_BYTES-4-18+8,-1200.5f);
    energy_history_put(rec+ENERGY_HISTORY_RECORD_BYTES-4,
                       energy_history_crc32(rec,ENERGY_HISTORY_RECORD_BYTES-4),4);
    energy_history_reset(&g);
    energy_history_rebase(&g,2311);
    assert(energy_history_restore(&g,rec,ENERGY_HISTORY_RECORD_BYTES));
    view_1h(&g);
    assert(is(out[46].grid,-1200.5f));
    rec[4]=3;
    energy_history_put(rec+ENERGY_HISTORY_RECORD_BYTES-4,
                       energy_history_crc32(rec,ENERGY_HISTORY_RECORD_BYTES-4),4);
    assert(!energy_history_restore(&g,rec,ENERGY_HISTORY_RECORD_BYTES));

    /* Fixed size: header, current slot sums, 1151 completed slots, CRC. */
    assert(ENERGY_HISTORY_RECORD_BYTES==20+48+(ENERGY_HISTORY_SLOTS-1)*18+4);

    /* Nothing recorded yet, or no room: nothing to save. */
    energy_history_reset(&h);
    assert(energy_history_encode(&h,rec,sizeof rec)==0);
    assert(energy_history_encode(NULL,rec,sizeof rec)==0);

    /* Rebase starts an empty history on a clock, or moves a started one to another
     * clock without losing data: the ring is kept by age. */
    energy_history_rebase(&h,1000);
    assert(h.started && h.slot==1000 && energy_history_view(&h,ENERGY_SPAN_1H,out)==ENERGY_CHART_POINTS);
    energy_history_reset(&h);
    at(&h,5,1000.0,4.0);
    at(&h,6,2000.0,5.0);
    energy_history_rebase(&h,1000006);
    view_1h(&h);
    assert(is(out[46].grid,1000.0) && is(out[47].grid,2000.0));
    at(&h,1000007,3000.0,6.0);
    view_1h(&h);
    assert(is(out[45].grid,1000.0) && is(out[46].grid,2000.0) && is(out[47].grid,3000.0));
    energy_history_rebase(NULL,1);

    /* Round trip at the same slot: identical chart, current slot included. */
    energy_history_reset(&h);
    at(&h,100,1000.0,4.0);
    at(&h,101,-500.0,2.5);
    at(&h,103,700.0,1.0);
    at(&h,103,900.0,3.0);       /* current slot average 800 W, 2 A */
    assert(energy_history_encode(&h,rec,ENERGY_HISTORY_RECORD_BYTES-1)==0);
    const size_t n=energy_history_encode(&h,rec,sizeof rec);
    assert(n==ENERGY_HISTORY_RECORD_BYTES);
    energy_history_reset(&g);
    assert(!energy_history_restore(&g,rec,n));          /* restore needs a started history */
    energy_history_rebase(&g,103);
    assert(energy_history_restore(&g,rec,n));
    view_1h(&g);
    assert(is(out[44].grid,1000.0) && is(out[45].grid,-500.0) && missing(out[46].grid) && is(out[47].grid,800.0));
    assert(is(out[44].phase[0],4.0) && is(out[45].phase[0],2.5) && is(out[47].phase[0],2.0));
    assert(missing(out[47].phase[1]) && missing(out[47].phase[2]) && missing(out[47].pv) && is(out[47].house,100.0));
    /* The restored current slot keeps its sample count: a new sample is weighted 1 of 3. */
    at(&g,103,2000.0,5.0);
    view_1h(&g);
    assert(is(out[47].grid,(700.0+900.0+2000.0)/3.0));

    /* Restored after an outage of 10 slots: points keep their wall-clock place,
     * the outage stays a gap and the saved current slot becomes a closed slot. */
    energy_history_reset(&g);
    energy_history_rebase(&g,113);
    assert(energy_history_restore(&g,rec,n));
    view_1h(&g);
    assert(is(out[34].grid,1000.0) && is(out[35].grid,-500.0) && missing(out[36].grid) && is(out[37].grid,800.0));
    assert(is(out[37].phase[0],2.0));
    for(int i=38;i<48;i++)assert(missing(out[i].grid));

    /* Restored data only fills gaps; what this run already measured wins. */
    energy_history_reset(&g);
    at(&g,101,4444.0,9.0);
    at(&g,104,10.0,1.0);
    assert(energy_history_restore(&g,rec,n));
    view_1h(&g);
    assert(is(out[43].grid,1000.0) && is(out[44].grid,4444.0) && is(out[44].phase[0],9.0) && is(out[46].grid,800.0) && is(out[47].grid,10.0));

    /* Older than the whole buffer: valid record, nothing to restore. */
    energy_history_reset(&g);
    energy_history_rebase(&g,103+ENERGY_HISTORY_SLOTS);
    assert(energy_history_restore(&g,rec,n));
    assert(energy_history_view(&g,ENERGY_SPAN_24H,out)==ENERGY_CHART_POINTS);
    for(int i=0;i<48;i++)assert(missing(out[i].grid));
    /* Partly older: only the part still inside 24 h comes back. */
    energy_history_reset(&g);
    energy_history_rebase(&g,100+ENERGY_HISTORY_SLOTS-1);   /* slot 100 is the oldest kept */
    assert(energy_history_restore(&g,rec,n));
    energy_history_view(&g,ENERGY_SPAN_24H,out);
    assert(is(out[0].grid,(1000.0-500.0+800.0)/3.0));
    energy_history_reset(&g);
    energy_history_rebase(&g,100+ENERGY_HISTORY_SLOTS);     /* slot 100 has just dropped out */
    assert(energy_history_restore(&g,rec,n));
    energy_history_view(&g,ENERGY_SPAN_24H,out);
    assert(is(out[0].grid,(-500.0+800.0)/2.0));

    /* A record from the future (clock wrong now or then) is refused, unchanged. */
    energy_history_reset(&g);
    energy_history_rebase(&g,102);
    assert(!energy_history_restore(&g,rec,n));
    view_1h(&g);
    for(int i=0;i<48;i++)assert(missing(out[i].grid));

    /* Malformed records are refused and change nothing. */
    energy_history_reset(&g);
    energy_history_rebase(&g,103);
    assert(!energy_history_restore(&g,rec,n-1));
    assert(!energy_history_restore(&g,NULL,n));
    assert(!energy_history_restore(NULL,rec,n));
    const size_t probes[]={0,4,6,8,12,30,n/2,n-5,n-1};
    for(size_t k=0;k<sizeof probes/sizeof probes[0];k++){
        memcpy(copy,rec,n);
        copy[probes[k]]^=0x40;          /* magic, version, size, slot, data, CRC */
        assert(!energy_history_restore(&g,copy,n));
    }
    view_1h(&g);
    for(int i=0;i<48;i++)assert(missing(out[i].grid));

    /* A valid CRC over non-finite values: they stay gaps, never numbers. */
    energy_history_reset(&h);
    at(&h,200,1.0,4.0);
    at(&h,201,50.0,4.0);
    h.grid[(h.head+ENERGY_HISTORY_SLOTS-1)%ENERGY_HISTORY_SLOTS]=INFINITY;
    const size_t m=energy_history_encode(&h,copy,sizeof copy);
    assert(m==n);
    energy_history_reset(&g);
    energy_history_rebase(&g,201);
    assert(energy_history_restore(&g,copy,m));
    view_1h(&g);
    assert(missing(out[46].grid) && is(out[46].phase[0],4.0) && is(out[47].grid,50.0));

    /* History clock: monotonic until UTC is trusted, then UTC for good. */
    energy_history_clock_t c;
    energy_history_clock_init(&c);
    assert(!c.utc && energy_history_clock_now(&c,5000)==5000);
    assert(!energy_history_save_due(&c,UINT64_C(10)*ENERGY_HISTORY_SAVE_MS));   /* never saves on boot time */
    assert(!energy_history_clock_use_utc(&c,5000,-1) && !energy_history_clock_use_utc(&c,5000,4999));
    assert(!energy_history_clock_use_utc(NULL,5000,INT64_C(1800000000000)));
    assert(!c.utc);
    assert(energy_history_clock_use_utc(&c,5000,INT64_C(1800000000000)));
    assert(c.utc && energy_history_clock_now(&c,6000)==UINT64_C(1800000001000));
    /* Later UTC readings never move the history clock (no jumps back or forward). */
    assert(!energy_history_clock_use_utc(&c,7000,INT64_C(1700000000000)));
    assert(energy_history_clock_now(&c,7000)==UINT64_C(1800000002000));
    /* Saved every ENERGY_HISTORY_SAVE_MS of uptime after the switch (15 min). */
    assert(ENERGY_HISTORY_SAVE_MS==15*60*1000);
    assert(!energy_history_save_due(&c,5000+ENERGY_HISTORY_SAVE_MS-1));
    assert(energy_history_save_due(&c,5000+ENERGY_HISTORY_SAVE_MS));
    assert(!energy_history_save_due(&c,5000+ENERGY_HISTORY_SAVE_MS+1000));
    assert(energy_history_save_due(&c,5000+2*ENERGY_HISTORY_SAVE_MS));
    /* After a long stall it saves once, then keeps the cadence from then on. */
    assert(energy_history_save_due(&c,5000+9*ENERGY_HISTORY_SAVE_MS));
    assert(!energy_history_save_due(&c,5000+10*ENERGY_HISTORY_SAVE_MS-1));
    assert(!energy_history_save_due(NULL,0));
    assert(energy_history_clock_now(NULL,42)==42);

    puts("ok");
    return 0;
}
"""


class EnergyHistoryRecordTests(unittest.TestCase):
    def test_record_round_trip_and_validation(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "t.c"
            exe = Path(tmp) / "t.exe"
            p.write_text(SOURCE)
            cmd = shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                "-I", str(MAIN), str(p), "-lm", "-o", str(exe)]
            subprocess.run(cmd, check=True)
            run = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertEqual(run.stdout.strip(), "ok")


if __name__ == "__main__":
    unittest.main()
