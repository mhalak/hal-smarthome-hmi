from pathlib import Path
import unittest

FW=Path(__file__).resolve().parents[2]/"firmware"

class RGBRestart(unittest.TestCase):
    def test_driver_geometry_preserves_real_pixel_count(self):
        display = FW / "components/bsp/display_touch"
        header = (display / "waveshare_rgb_lcd_port.h").read_text()
        self.assertIn("EXAMPLE_RGB_BOUNCE_PIXELS", header)
        self.assertIn(".bounce_buffer_size_px = EXAMPLE_RGB_BOUNCE_PIXELS,",
                      (display / "waveshare_rgb_lcd_port.c").read_text())
        self.assertNotIn("EXAMPLE_RGB_BOUNCE_BUFFER_SIZE", header)

    def test_forced_restart_resets_selector_under_driver_lock(self):
        self.assertIn("rgb_restart.cmake",(FW/"CMakeLists.txt").read_text())
        patch=(FW/"rgb_restart.cmake").read_text()
        start=patch.index("portENTER_CRITICAL_ISR(&panel->spinlock)")
        reset=patch.index("panel->bb_eof_count = 0;",start)
        self.assertIn("portEXIT_CRITICAL_ISR(&panel->spinlock)",patch[reset:])
        self.assertIn("CMAKE_CURRENT_BINARY_DIR",patch)

    def test_details_follow_system_health(self):
        view=(FW/"components/application/gui_framework/gmr_explorer_view.c").read_text()
        self.assertIn("diagnostics_request_details(diagnostics_global(),show_health",view)
        self.assertIn("diagnostics_request_details(diagnostics_global(),false)",view)
        manager=(FW/"components/platform_services/system_manager/system_manager.c").read_text()
        self.assertIn("periodic&&diagnostics_details_requested(diag)",manager)
        self.assertIn("if(details)SAMPLE_TIMED(SAMPLE_TASKS",manager)
        self.assertIn("if(details)SAMPLE_TIMED(SAMPLE_INTERNAL",manager)
        self.assertIn("if(details)SAMPLE_TIMED(SAMPLE_PSRAM",manager)
    def test_scan_counter_ignores_startup_and_recovers(self):
        import os, shlex, subprocess, tempfile
        src=r"""
#include <assert.h>
#include "hmi_rgb_scan.h"
hmi_rgb_scan_t hmi_rgb_scan;
static unsigned faults;
static void fault(uint32_t seq,unsigned count,unsigned expected){
    assert(seq==3+faults && count==23+2*faults && expected==24);
    faults++;
}
int main(void){
    hmi_rgb_scan.anomaly=fault;
    hmi_rgb_scan_note(0,24);
    hmi_rgb_scan_note(23,24);
    assert(hmi_rgb_scan.bad==0);
    hmi_rgb_scan_note(23,24);
    hmi_rgb_scan_note(25,24);
    hmi_rgb_scan_note(24,24);
    assert(hmi_rgb_scan.seq==5 && hmi_rgb_scan.bad==2);
    assert(hmi_rgb_scan.run==0 && hmi_rgb_scan.longest==2);
    assert(faults==2);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)
            (p/"scan.c").write_text(src)
            exe=p/("scan.exe" if os.name=="nt" else "scan")
            subprocess.run(shlex.split(os.environ.get("CC","cc"))+[
                "-std=c11","-Wall","-Werror","-I",str(FW/"components/bsp/display_touch"),
                str(p/"scan.c"),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
