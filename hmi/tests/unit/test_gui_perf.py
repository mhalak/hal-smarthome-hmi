"""Opt-in GUI work counters (#114)."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

GUI = Path(__file__).resolve().parents[2] / "firmware/components/application/gui_framework"

SOURCE = r"""
#include "gui_perf.h"
#include <assert.h>
#include <stddef.h>
#include <stdint.h>

static uint64_t now;
static uint64_t clock_fn(void){return now;}

int main(void)
{
    gui_perf_snapshot_t a,b,d;
    gui_perf_reset();
    gui_perf_read(&a);
    for(unsigned i=0;i<GUI_PERF_COUNTER_COUNT;i++)assert(a.counter[i]==0);
    assert(a.area_px==0&&a.span[GUI_PERF_SPAN_UI_APPLY].count==0);
    /* Counters. An unknown id is ignored. */
    gui_perf_count(GUI_PERF_ANIM_CALLBACKS);gui_perf_count(GUI_PERF_ANIM_CALLBACKS);
    gui_perf_count(GUI_PERF_CHART_BUILDS);gui_perf_count(GUI_PERF_COUNTER_COUNT);gui_perf_count(999);
    /* Rectangles: inclusive coordinates; empty and inverted ones count as a request with zero area. */
    gui_perf_rect(0,0,9,4);                 /* 10 x 5 = 50 */
    gui_perf_rect(5,5,5,5);                 /* single pixel */
    gui_perf_rect(10,10,9,20);              /* inverted */
    gui_perf_full(384000u);
    gui_perf_read(&a);
    assert(a.counter[GUI_PERF_ANIM_CALLBACKS]==2&&a.counter[GUI_PERF_CHART_BUILDS]==1);
    assert(a.counter[GUI_PERF_RECTS]==4&&a.counter[GUI_PERF_FULL_BODY]==1&&a.area_px==50u+1u+384000u);
    /* Phases: every draw counts, only a changed phase is a new one (the first draw is new). */
    gui_perf_reset();
    gui_perf_phase(7);gui_perf_phase(7);gui_perf_phase(8);gui_perf_phase(7);
    gui_perf_read(&a);
    assert(a.counter[GUI_PERF_ANIM_DRAWS]==4&&a.counter[GUI_PERF_ANIM_PHASES]==3);
    gui_perf_reset();gui_perf_phase(0);gui_perf_read(&a);
    assert(a.counter[GUI_PERF_ANIM_PHASES]==1);       /* phase zero is a valid first phase */
    /* Spans need a clock: without one nothing is recorded and begin is zero. */
    gui_perf_reset();
    assert(gui_perf_begin()==0);
    gui_perf_end(GUI_PERF_SPAN_UI_APPLY,0);
    gui_perf_read(&a);
    assert(a.span[GUI_PERF_SPAN_UI_APPLY].count==0);
    gui_perf_set_clock(clock_fn);
    now=1000;
    uint64_t t=gui_perf_begin();now=1250;gui_perf_end(GUI_PERF_SPAN_GMR_READ,t);
    t=gui_perf_begin();now=2000;gui_perf_end(GUI_PERF_SPAN_GMR_READ,t);        /* 750 us */
    t=gui_perf_begin();now=1;gui_perf_end(GUI_PERF_SPAN_GMR_READ,t);           /* clock stepped back */
    t=0;now=UINT64_MAX;gui_perf_end(GUI_PERF_SPAN_UI_APPLY,t);                  /* saturates */
    gui_perf_end(GUI_PERF_SPAN_COUNT,0);                                       /* unknown span */
    gui_perf_read(&a);
    assert(a.span[GUI_PERF_SPAN_GMR_READ].count==2&&a.span[GUI_PERF_SPAN_GMR_READ].sum_us==1000u);
    assert(a.span[GUI_PERF_SPAN_GMR_READ].max_us==750u);
    assert(a.span[GUI_PERF_SPAN_UI_APPLY].max_us==UINT32_MAX);
    /* Delta is modulo 2^32 and keeps the since-boot maximum. */
    b=a;
    b.counter[GUI_PERF_RECTS]=5;a.counter[GUI_PERF_RECTS]=UINT32_MAX-1u;   /* wrapped by 7 */
    b.area_px=10;a.area_px=UINT32_MAX-4u;                                  /* wrapped by 15 */
    b.span[GUI_PERF_SPAN_GMR_READ].count+=3;b.span[GUI_PERF_SPAN_GMR_READ].sum_us+=600;
    b.span[GUI_PERF_SPAN_GMR_READ].max_us=900;
    gui_perf_delta(&b,&a,&d);
    assert(d.counter[GUI_PERF_RECTS]==7u&&d.area_px==15u);
    assert(d.span[GUI_PERF_SPAN_GMR_READ].count==3&&d.span[GUI_PERF_SPAN_GMR_READ].sum_us==600u);
    assert(d.span[GUI_PERF_SPAN_GMR_READ].max_us==900u);
    /* Null arguments are ignored. */
    gui_perf_read(NULL);gui_perf_delta(NULL,&a,&d);gui_perf_delta(&a,NULL,&d);gui_perf_delta(&a,&b,NULL);
    /* Macros: on or off as configured at build time. */
    gui_perf_reset();
    int ran=0;
    GUI_PERF_COUNT(GUI_PERF_ANIM_CALLBACKS);
    GUI_PERF_RECT(0,0,1,1);
    GUI_PERF_FULL(4);
    GUI_PERF_PHASE(1);
    now=0;
    GUI_PERF_TIMED(GUI_PERF_SPAN_HISTORY_VIEW,ran++);
    assert(ran==1);                                   /* the statement always runs */
    gui_perf_read(&a);
#ifdef CONFIG_HMI_UI_PERF_COUNTERS
    assert(a.counter[GUI_PERF_ANIM_CALLBACKS]==1&&a.counter[GUI_PERF_RECTS]==2&&a.counter[GUI_PERF_ANIM_PHASES]==1);
    assert(a.span[GUI_PERF_SPAN_HISTORY_VIEW].count==1);
#else
    assert(a.counter[GUI_PERF_ANIM_CALLBACKS]==0&&a.counter[GUI_PERF_RECTS]==0&&a.span[GUI_PERF_SPAN_HISTORY_VIEW].count==0);
#endif
    return 0;
}
"""


class GuiPerfTests(unittest.TestCase):
    def run_with(self, defines):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            test = path / "test.c"
            test.write_text(SOURCE)
            exe = path / ("test.exe" if os.name == "nt" else "test")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic", *defines,
                "-I", str(GUI), str(test), str(GUI / "gui_perf.c"), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

    def test_counters_disabled(self):
        self.run_with([])

    def test_counters_enabled(self):
        self.run_with(["-DCONFIG_HMI_UI_PERF_COUNTERS=1"])
