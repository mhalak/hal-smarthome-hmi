"""The live variant registers the RGB panel callbacks with an internal-RAM context.

With CONFIG_LCD_RGB_ISR_IRAM_SAFE (#103) ESP-IDF rejects RGB panel callbacks
whose user context is not in internal RAM. The live System Manager makes
plain malloc prefer PSRAM before graphics start (to leave internal RAM for
Wi-Fi), so the LVGL adapter's calloc'ed bridge context landed in PSRAM, the
registration failed and startup stalled at "Acquire startup LVGL lock"
(PR #110 hardware report). Display registration must therefore run with the
default internal-first threshold and restore the PSRAM preference after it.
"""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[3]
PORT = ROOT / "hmi/firmware/components/graphics/graphics_port.c"
CMAKE = ROOT / "hmi/firmware/components/graphics/CMakeLists.txt"
SYSTEM = ROOT / "hmi/firmware/components/platform_services/system_manager/system_manager.c"


class LiveRgbCallbackContext(unittest.TestCase):
    def test_live_prefers_psram_before_graphics_start(self):
        # The precondition that makes the bracket necessary.
        self.assertIn("heap_caps_malloc_extmem_enable(0);", SYSTEM.read_text())

    def test_display_registration_runs_internal_first(self):
        text = PORT.read_text()
        guard = re.escape("#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE) && CONFIG_LCD_RGB_ISR_IRAM_SAFE")
        pattern = (guard + r".*?heap_caps_malloc_extmem_enable\(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL\);"
                   r".*?#endif\s*lv_display_t \*display=esp_lv_adapter_register_display\(&display_config\);\s*"
                   + guard + r"\s*heap_caps_malloc_extmem_enable\(0\);\s*#endif")
        self.assertRegex(text, re.compile(pattern, re.S))
        self.assertIn('#include "esp_heap_caps.h"', text)

    def test_graphics_declares_the_heap_dependency(self):
        self.assertRegex(CMAKE.read_text(), r"PRIV_REQUIRES[^)]*\bheap\b")


if __name__ == "__main__":
    unittest.main()
