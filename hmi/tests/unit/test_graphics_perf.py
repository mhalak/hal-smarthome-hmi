"""Portable display refresh statistics (fps, refresh duration)."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

GRAPHICS = Path(__file__).resolve().parents[2] / "firmware/components/graphics"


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
