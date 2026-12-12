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
