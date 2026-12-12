"""Frame-rate independent pulse phase of the Energy flow animation (#115)."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ENERGY = Path(__file__).resolve().parents[2] / "firmware/components/application/energy"

SOURCE = r"""
#include <assert.h>
#include <stdint.h>
#include "energy_flow_phase.h"

/* Advance at `hz` for `ms` milliseconds, ticks at floor(i*1000/hz); returns the phase at the end. */
static uint32_t run(unsigned hz,uint32_t ms,uint32_t offset)
{
    energy_flow_phase_t s={0};
    uint32_t phase=0;
    for(unsigned i=0;(uint64_t)i*1000u/hz<=ms;i++)
        phase=energy_flow_phase_advance(&s,offset+(uint32_t)((uint64_t)i*1000u/hz));
    return phase;
}
int main(void)
{
    /* Equal travel at 50 design px/s whatever the callback rate, including rates that do not divide 1000. */
    const unsigned rates[]={10,20,25,30,39,47};
    for(unsigned i=0;i<sizeof rates/sizeof *rates;i++){
        assert(run(rates[i],1000,0)==50u);
        assert(run(rates[i],10000,0)==500u);
    }
    /* The first update only anchors the phase. */
    energy_flow_phase_t s={0};
    assert(energy_flow_phase_advance(&s,12345)==0);
    /* A repeated tick does not move the phase. */
    assert(energy_flow_phase_advance(&s,12345)==0);
    /* The fractional remainder is kept: 7 ms is 0.35 px, three of them are 1 px. */
    assert(energy_flow_phase_advance(&s,12352)==0);
    assert(energy_flow_phase_advance(&s,12359)==0);
    assert(energy_flow_phase_advance(&s,12366)==1);
    /* A delayed callback advances by the real elapsed travel and does not replay the missed ticks. */
    memset(&s,0,sizeof s);
    assert(energy_flow_phase_advance(&s,0)==0);
    assert(energy_flow_phase_advance(&s,100)==5);
    assert(energy_flow_phase_advance(&s,700)==35);
    assert(energy_flow_phase_advance(&s,800)==40);
    /* After a long pause (hidden page, stall) motion resumes from the same phase instead of jumping. */
    assert(energy_flow_phase_advance(&s,800+ENERGY_FLOW_RESUME_MS)==40+100);   /* at the limit: real travel */
    memset(&s,0,sizeof s);
    (void)energy_flow_phase_advance(&s,0);
    (void)energy_flow_phase_advance(&s,100);
    assert(energy_flow_phase_advance(&s,100+ENERGY_FLOW_RESUME_MS+1)==5);      /* beyond the limit: no jump */
    assert(energy_flow_phase_advance(&s,100+ENERGY_FLOW_RESUME_MS+101)==10);   /* and travel continues */
    /* The millisecond tick wraps at 2^32. */
    memset(&s,0,sizeof s);
    (void)energy_flow_phase_advance(&s,UINT32_MAX-49u);
    assert(energy_flow_phase_advance(&s,50u)==5);
    /* Rates survive a wrap of the tick as well. */
    assert(run(30,1000,UINT32_MAX-499u)==50u);
    /* A null state is ignored. */
    assert(energy_flow_phase_advance(NULL,5)==0);
    return 0;
}
"""


class EnergyFlowPhaseTests(unittest.TestCase):
    def test_phase_helper(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            test = path / "test.c"
            test.write_text("#include <string.h>\n" + SOURCE)
            exe = path / ("test.exe" if os.name == "nt" else "test")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(ENERGY), str(test), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

    def test_draw_uses_one_snapshot_per_animation_update(self):
        source = (ENERGY / "energy_overview.c").read_text(encoding="utf-8")
        draw = source[source.index("static void draw_flow("):]
        draw = draw[:draw.index("\nstatic ", 10)]
        self.assertNotIn("lv_tick_get", draw, "draw_flow must not read the tick: clips would differ")
        self.assertIn("flow_phase.phase", draw)
        animate = source[source.index("static void animate_flow("):source.index("static void draw_flow(")]
        self.assertEqual(animate.count("energy_flow_phase_advance("), 1)
        self.assertEqual(source.count("lv_tick_get()"), 1, "the tick is read once, in animate_flow")
