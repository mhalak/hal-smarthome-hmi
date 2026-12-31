"""Run the target event producers and FIFO with a deterministic clock and ISR."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

COMP = Path(__file__).resolve().parents[2] / "firmware/components"
LOG = COMP / "platform_services/logger"


class TimelineTests(unittest.TestCase):
    def test_event_order_and_overload(self):
        self.run_timeline("hmi_timeline_test.c")

    def test_paged_checkpoint_with_refresh_and_rgb(self):
        self.run_timeline("history_timeline.c")

    def run_timeline(self, case):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "freertos").mkdir()
            (root / "freertos/FreeRTOS.h").write_text("""
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portMUX_TRY_LOCK 0
#define portENTER_CRITICAL(p) assert(++*(p)==1)
#define portEXIT_CRITICAL(p) assert(--*(p)==0)
#define portTRY_ENTER_CRITICAL_ISR(p,t) (busy?0:++*(p))
#define portEXIT_CRITICAL_ISR(p) portEXIT_CRITICAL(p)
extern int busy;
""")
            (root / "esp_attr.h").write_text("#define IRAM_ATTR\n#define DRAM_ATTR\n")
            (root / "esp_timer.h").write_text("#include <stdint.h>\nint64_t esp_timer_get_time(void);\n")
            # Exercise the actual panel constants without pulling in the vendor SDK.
            display = COMP / "bsp/display_touch"
            header = (display / "waveshare_rgb_lcd_port.h").read_text()
            (root / "geometry.h").write_text(header[header.index("#define EXAMPLE_LCD_H_RES"):
                                                      header.index("#define EXAMPLE_LCD_IO_RGB_DISP")])
            exe = root / "timeline.exe"
            subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=c11",
                            "-Wall", "-Wextra", "-Werror", "-UNDEBUG", "-include", "assert.h",
                            "-I", tmp, "-I", str(LOG / "include"), "-I", str(display),
                            "-DCONFIG_HMI_DIAG_LOG_INTERVAL_S=10",
                            "-I", str(COMP / "platform_services/system_manager/private"),
                            "-I", str(COMP / "bsp/storage"),
                            str(COMP / "bsp/storage/storage_port.c"),
                            str(Path(__file__).with_name(case)),
                            str(LOG / "hmi_timeline.c"), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
