"""Host checks for the isolated live display trial."""
from pathlib import Path
import subprocess
import tempfile
import unittest

FW = Path(__file__).resolve().parents[2] / "firmware"


class LivePacing(unittest.TestCase):
    def test_deadlines_and_scan_counts(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "probe"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-I", str(FW / "components"), "-x", "c", "-", "-o", str(exe)],
                           input=r"""
#include <assert.h>
#include "application/gui_framework/live_trace.h"
#include "application/energy/live_pacing.h"
#include "graphics/private/live_scans.h"
int main(void) {
    live_pacing_t clock = {.last_ms=UINT32_MAX-50};
    unsigned draws=0;
    for (unsigned ms=5; ms<=10000; ms+=5)
        draws+=live_due(&clock,UINT32_MAX-50+ms);
    assert(draws==450);
    assert(live_due(&clock,clock.last_ms+500));
    assert(!live_due(&clock,clock.last_ms));
    live_trace_t q={0};
    live_record_t rec;
    assert(!trace_pop(&q,&rec));
    trace_frame(&q,5,0);
    trace_frame(&q,50005,1);
    assert(!trace_pop(&q,&rec));
    q.pending.buckets=48;
    q.pending.slot_us=50100;
    q.pending.chart_us=50400;
    q.pending.chart_calls=3;
    q.pending.render_us=51000;
    trace_frame(&q,203805,2);
    assert(trace_pop(&q,&rec));
    assert(rec.end_us==203805 && rec.gap_us==153800 && rec.mode==2);
    assert(rec.buckets==48 && rec.slot_us==50100 && rec.chart_calls==3);
    assert(rec.render_us==51000 && rec.chart_us==50400);
    trace_frame(&q,254000,0);
    assert(trace_pop(&q,&rec) && !rec.slot_us && !rec.chart_calls && !rec.render_us);
    q.pending.slot_us=254123;
    trace_frame(&q,280000,1);
    assert(trace_pop(&q,&rec) && rec.slot_us==254123);
    q.pending.buckets=48;
    trace_frame(&q,306000,1);
    assert(trace_pop(&q,&rec) && rec.buckets==48);
    for(unsigned i=0;i<TRACE_CAP+1;i++)trace_frame(&q,400000+i*60000,1);
    assert(trace_lost(&q)==1);
    for(unsigned i=0;i<TRACE_CAP;i++)
        assert(trace_pop(&q,&rec) && rec.end_us==400000+i*60000);
    assert(!trace_pop(&q,&rec));
    live_scans_t s={0};
    live_sample(&s,0,29999);
    live_sample(&s,25625,0);
    live_sample(&s,76875,2);
    live_sample(&s,77000,2);
    assert(s.n==3 && s.edges==3 && s.gaps==1 && s.same==1 && s.max_us==51250);
    live_sample(&s,80000,-1);
    live_sample(&s,90000,10);
    assert(s.n==3 && s.lost==1);
    live_sample(&s,800090000,100);
    assert(s.n==3 && s.lost==2);
}
""", text=True, check=True)
            subprocess.run([exe], check=True)

    def test_live_only(self):
        for name in ("", ".bench", ".hwtest", ".live"):
            self.assertEqual("CONFIG_HMI_LIVE_SCAN_TRIAL=y" in
                             (FW / f"sdkconfig{name}.defaults").read_text().splitlines(),
                             name == ".live")
