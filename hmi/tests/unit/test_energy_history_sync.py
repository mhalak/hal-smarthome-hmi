"""Exercise the live Energy sampler as the trusted clock and saved chart arrive."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

UNIT = Path(__file__).resolve().parent
COMP = UNIT.parents[1] / "firmware/components"
ENERGY = COMP / "application/energy"

STUBS = {
    "sdkconfig.h": "#define CONFIG_HMI_DEVELOPMENT_SIMULATOR 0\n#define CONFIG_HMI_DIAG_LOG_INTERVAL_S 10\n",
    "esp_log.h": "#define ESP_LOGI(...) ((void)0)\n#define ESP_LOGW(...) ((void)0)\n",
    "esp_heap_caps.h": "#include <stdlib.h>\n#define heap_caps_calloc(n,s,flags) calloc(n,s)\n",
    "lvgl.h": """#pragma once
#include <stdint.h>
typedef struct lv_obj lv_obj_t;
typedef struct lv_timer lv_timer_t;
lv_timer_t *lv_timer_create(void (*callback)(lv_timer_t *), uint32_t period, void *arg);
""",
}


class HistorySyncTest(unittest.TestCase):
    def test_first_utc_sample(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            for name, body in STUBS.items():
                (directory / name).write_text(body, encoding="utf-8")
            exe = directory / "sync.exe"
            subprocess.run([
                *shlex.split(os.environ.get("CC", "cc")), "-std=c11",
                "-Wall", "-Wextra", "-Werror", "-UNDEBUG",
                "-I", tmp, "-I", str(ENERGY), "-I", str(COMP / "gmr/include"),
                "-I", str(COMP / "application/gui_framework"),
                "-I", str(COMP / "platform_services/logger/include"),
                str(UNIT / "energy_history_sync.c"), str(ENERGY / "energy_live.c"),
                "-lm", "-o", str(exe),
            ], check=True)
            # Each process has a fresh sampler, just as on a new boot.
            for elapsed in (74999, 75000, 300000, 3600000, 86400000):
                for reading in ("zero", "stale"):
                    with self.subTest(first_utc_ms=elapsed, reading=reading):
                        subprocess.run([str(exe), str(elapsed), reading], check=True)


if __name__ == "__main__":
    unittest.main()
