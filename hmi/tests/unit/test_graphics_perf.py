"""Portable display refresh statistics (fps, refresh duration)."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

GRAPHICS = Path(__file__).resolve().parents[2] / "firmware/components/graphics"


def build_and_run(source):
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        test = path / "test.c"
        test.write_text(source)
        exe = path / ("test.exe" if os.name == "nt" else "test")
        cc = shlex.split(os.environ.get("CC", "cc"))
        subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
            "-I", str(GRAPHICS / "include"), str(test),
            str(GRAPHICS / "graphics_perf.c"), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


class GraphicsPerfTests(unittest.TestCase):
    def test_windows_idle_and_boundaries(self):
        source = r"""
#include "graphics_perf.h"
#include <assert.h>
#include <stddef.h>

int main(void)
{
    graphics_perf_t p;
    graphics_perf_snapshot_t s;
    graphics_perf_reset(&p);
    /* Nothing measured yet: not valid, and zero is not reported as a measurement. */
    graphics_perf_snapshot(&p,0,&s);
    assert(!s.valid&&s.fps_x10==0&&s.frames_total==0);
    /* 30 frames of 8 ms (one late frame of 40 ms) inside the first second. Time zero is valid. */
    graphics_perf_reset(&p);
    for(unsigned i=0;i<30;i++)graphics_perf_frame(&p,(uint64_t)i*33000u,i==10?40000u:8000u);
    graphics_perf_snapshot(&p,29u*33000u,&s);          /* window not yet complete */
    assert(!s.valid&&s.frames_total==30&&s.slow_frames==1&&s.render_worst_us==40000);
    graphics_perf_snapshot(&p,1000000u,&s);            /* exactly one window: closes */
    assert(s.valid&&s.fps_x10==300&&s.render_max_us==40000);
    assert(s.render_avg_us==(29u*8000u+40000u)/30u);
    /* Idle screen: the next window holds no frame, so fps decays to 0 while the totals stay. */
    graphics_perf_snapshot(&p,2000000u,&s);
    assert(s.valid&&s.fps_x10==0&&s.render_avg_us==0&&s.render_max_us==0);
    assert(s.frames_total==30&&s.slow_frames==1&&s.render_worst_us==40000);
    /* A long gap is one window covering the whole gap: 1 frame in 4 s is 0.3 fps (rounded). */
    graphics_perf_reset(&p);
    graphics_perf_frame(&p,0,1000);
    graphics_perf_frame(&p,4000000u,2000);             /* closes the first window (1 frame / 4 s) */
    graphics_perf_snapshot(&p,5000000u,&s);
    assert(s.valid&&s.frames_total==2);
    /* 1 frame/4 s -> fps_x10 = round(2.5) = 3 evaluated at the closing of the first window. */
    graphics_perf_reset(&p);
    graphics_perf_frame(&p,0,1000);
    graphics_perf_snapshot(&p,4000000u,&s);
    assert(s.valid&&s.fps_x10==3);
    /* Slow-frame boundary: exactly 33333 us is not slow, one more microsecond is. */
    graphics_perf_reset(&p);
    graphics_perf_frame(&p,0,GRAPHICS_PERF_SLOW_US);
    graphics_perf_snapshot(&p,0,&s);
    assert(s.slow_frames==0);
    graphics_perf_frame(&p,1,GRAPHICS_PERF_SLOW_US+1);
    graphics_perf_snapshot(&p,1,&s);
    assert(s.slow_frames==1&&s.render_worst_us==GRAPHICS_PERF_SLOW_US+1);
    /* Zero-length refresh is valid; a clock that steps back never closes a window or corrupts state. */
    graphics_perf_reset(&p);
    graphics_perf_frame(&p,5000000u,0);
    graphics_perf_frame(&p,4000000u,0);
    graphics_perf_snapshot(&p,3000000u,&s);
    assert(!s.valid&&s.frames_total==2);
    /* Worst refresh since boot survives window changes. */
    graphics_perf_reset(&p);
    graphics_perf_frame(&p,0,90000u);
    graphics_perf_snapshot(&p,1000000u,&s);
    assert(s.render_max_us==90000);
    graphics_perf_frame(&p,1500000u,1000u);
    graphics_perf_snapshot(&p,2000000u,&s);
    assert(s.render_max_us==1000&&s.render_worst_us==90000);
    /* Null arguments are ignored. */
    graphics_perf_reset(NULL);graphics_perf_frame(NULL,0,0);graphics_perf_snapshot(NULL,0,&s);graphics_perf_snapshot(&p,0,NULL);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            test = path / "test.c"
            test.write_text(source)
            exe = path / ("test.exe" if os.name == "nt" else "test")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(GRAPHICS / "include"), str(test),
                str(GRAPHICS / "graphics_perf.c"), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

    def test_interval_histogram(self):
        source = r"""
#include "graphics_perf.h"
#include <assert.h>
#include <stddef.h>
#include <stdint.h>

int main(void)
{
    graphics_perf_t p;
    graphics_perf_interval_t w,t;
    /* Nothing measured: no samples and no invented percentile. */
    graphics_perf_reset(&p);
    graphics_perf_interval_snapshot(&p,0,&w,&t);
    assert(!w.valid&&w.samples==0&&w.p95_us==0&&t.samples==0&&!t.valid);
    /* The first completion has no predecessor, so it is not an interval. */
    graphics_perf_frame(&p,100,1000);
    graphics_perf_interval_snapshot(&p,100,&w,&t);
    assert(t.samples==0);
    /* 30 completions 33 ms apart: 29 intervals. A bin is [n ms,n+1 ms). */
    graphics_perf_reset(&p);
    for(unsigned i=0;i<30;i++)graphics_perf_frame(&p,(uint64_t)i*33000u,5000u);
    graphics_perf_interval_snapshot(&p,1000000u,&w,&t);
    assert(w.valid&&w.samples==29&&w.max_us==33000u&&w.bins[33]==29);
    /* Upper bin edge is 34 ms but a percentile never exceeds the exact maximum. */
    assert(w.p50_us==33000u&&w.p95_us==33000u&&w.p99_us==33000u);
    assert(t.valid&&t.samples==29&&t.max_us==33000u);
    /* 30 FPS on a 39 Hz panel alternates 25.6 and 51.3 ms; windows are combined before percentiles. */
    graphics_perf_reset(&p);
    {
        uint64_t now=0;
        graphics_perf_frame(&p,now,1000);
        for(unsigned i=0;i<40;i++){now+=(i&1)?51300u:25600u;graphics_perf_frame(&p,now,1000);}
    }
    graphics_perf_interval_snapshot(&p,3000000u,&w,&t);
    assert(t.samples==40&&t.bins[25]==20&&t.bins[51]==20);
    assert(t.p50_us==26000u);                 /* rank 20 of 40 is in the 25 ms bin */
    assert(t.p95_us==51300u&&t.p99_us==51300u&&t.max_us==51300u);
    /* Nearest rank: 100 x 10 ms and one 20 ms. P99 is the 100th value, not the maximum. */
    graphics_perf_reset(&p);
    {
        uint64_t now=0;
        graphics_perf_frame(&p,now,100);
        for(unsigned i=0;i<100;i++){now+=10000u;graphics_perf_frame(&p,now,100);}
        now+=20000u;graphics_perf_frame(&p,now,100);
    }
    graphics_perf_interval_snapshot(&p,2000000u,&w,&t);
    assert(t.samples==101&&t.p99_us==11000u&&t.max_us==20000u);
    /* Overflow bin: 150 ms is counted and reported explicitly; its percentile is the exact max. */
    graphics_perf_reset(&p);
    graphics_perf_frame(&p,0,100);
    graphics_perf_frame(&p,150000u,100);
    graphics_perf_interval_snapshot(&p,150000u,&w,&t);
    assert(t.samples==1&&t.overflow==1&&t.bins[GRAPHICS_PERF_BINS]==1&&t.p99_us==150000u);
    /* An idle gap (>= GRAPHICS_PERF_IDLE_US) is counted separately and is no interval sample. */
    graphics_perf_reset(&p);
    graphics_perf_frame(&p,0,100);
    graphics_perf_frame(&p,GRAPHICS_PERF_IDLE_US-1,100);
    graphics_perf_frame(&p,2u*GRAPHICS_PERF_IDLE_US-1,100);
    graphics_perf_interval_snapshot(&p,2u*GRAPHICS_PERF_IDLE_US-1,&w,&t);
    assert(t.samples==1&&t.idle_gaps==1&&t.overflow==1);
    /* A clock that steps back (or wraps) yields no sample and does not corrupt the next interval. */
    graphics_perf_reset(&p);
    graphics_perf_frame(&p,UINT64_MAX-1000u,100);
    graphics_perf_frame(&p,500u,100);
    graphics_perf_frame(&p,10500u,100);
    graphics_perf_interval_snapshot(&p,10500u,&w,&t);
    assert(t.samples==1&&t.max_us==10000u);
    /* Idle window: the last window decays to empty while the totals stay. */
    graphics_perf_reset(&p);
    graphics_perf_frame(&p,0,100);
    graphics_perf_frame(&p,10000u,100);
    graphics_perf_interval_snapshot(&p,1000000u,&w,&t);
    assert(w.valid&&w.samples==1);
    graphics_perf_interval_snapshot(&p,2000000u,&w,&t);
    assert(w.valid&&w.samples==0&&w.max_us==0&&t.samples==1);
    /* Null arguments are ignored; either output may be omitted. */
    graphics_perf_interval_snapshot(NULL,0,&w,&t);
    graphics_perf_interval_snapshot(&p,0,NULL,NULL);
    graphics_perf_interval_snapshot(&p,0,&w,NULL);
    graphics_perf_interval_snapshot(&p,0,NULL,&t);
    return 0;
}
"""
        build_and_run(source)

    def test_pipeline_spans(self):
        source = r"""
#include "graphics_perf.h"
#include <assert.h>
#include <stddef.h>
#include <stdint.h>

int main(void)
{
    graphics_perf_t p;
    graphics_perf_span_t s[GRAPHICS_SPAN_COUNT];
    graphics_perf_reset(&p);
    /* Unobserved spans stay at zero samples: the caller reports them as unavailable. */
    graphics_perf_spans(&p,s);
    for(unsigned i=0;i<GRAPHICS_SPAN_COUNT;i++)assert(s[i].count==0&&s[i].sum_us==0&&s[i].max_us==0);
    /* begin/end pairs accumulate count, sum and exact max. */
    graphics_perf_span_begin(&p,GRAPHICS_SPAN_RENDER,1000);
    graphics_perf_span_end(&p,GRAPHICS_SPAN_RENDER,1400);
    graphics_perf_span_begin(&p,GRAPHICS_SPAN_RENDER,5000);
    graphics_perf_span_end(&p,GRAPHICS_SPAN_RENDER,5100);
    graphics_perf_span_begin(&p,GRAPHICS_SPAN_FLUSH,0);                 /* time zero is valid */
    graphics_perf_span_end(&p,GRAPHICS_SPAN_FLUSH,0);                   /* zero length is valid */
    graphics_perf_spans(&p,s);
    assert(s[GRAPHICS_SPAN_RENDER].count==2&&s[GRAPHICS_SPAN_RENDER].sum_us==500&&s[GRAPHICS_SPAN_RENDER].max_us==400);
    assert(s[GRAPHICS_SPAN_FLUSH].count==1&&s[GRAPHICS_SPAN_FLUSH].sum_us==0);
    assert(s[GRAPHICS_SPAN_WAIT].count==0);
    /* An end without a begin, a repeated end, a clock that stepped back and an unknown id record nothing. */
    graphics_perf_span_end(&p,GRAPHICS_SPAN_WAIT,10);
    graphics_perf_span_end(&p,GRAPHICS_SPAN_RENDER,6000);
    graphics_perf_span_begin(&p,GRAPHICS_SPAN_WAIT,100);
    graphics_perf_span_end(&p,GRAPHICS_SPAN_WAIT,50);
    graphics_perf_span_begin(&p,GRAPHICS_SPAN_COUNT,0);
    graphics_perf_span_end(&p,GRAPHICS_SPAN_COUNT,1);
    graphics_perf_spans(&p,s);
    assert(s[GRAPHICS_SPAN_RENDER].count==2&&s[GRAPHICS_SPAN_WAIT].count==0);
    /* A begin that is never ended is replaced by the next begin. */
    graphics_perf_span_begin(&p,GRAPHICS_SPAN_WAIT,100);
    graphics_perf_span_begin(&p,GRAPHICS_SPAN_WAIT,300);
    graphics_perf_span_end(&p,GRAPHICS_SPAN_WAIT,310);
    graphics_perf_spans(&p,s);
    assert(s[GRAPHICS_SPAN_WAIT].count==1&&s[GRAPHICS_SPAN_WAIT].sum_us==10);
    /* Saturation of one very long span. */
    graphics_perf_span_begin(&p,GRAPHICS_SPAN_FLUSH,0);
    graphics_perf_span_end(&p,GRAPHICS_SPAN_FLUSH,UINT64_MAX);
    graphics_perf_spans(&p,s);
    assert(s[GRAPHICS_SPAN_FLUSH].max_us==UINT32_MAX);
    /* Null arguments are ignored. */
    graphics_perf_span_begin(NULL,GRAPHICS_SPAN_RENDER,0);graphics_perf_span_end(NULL,GRAPHICS_SPAN_RENDER,0);
    graphics_perf_spans(NULL,s);graphics_perf_spans(&p,NULL);
    return 0;
}
"""
        build_and_run(source)
