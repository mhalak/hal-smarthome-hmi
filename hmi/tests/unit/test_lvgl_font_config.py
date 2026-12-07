"""Every built-in LVGL font used by the firmware is enabled in the shared config."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[3]
FW = ROOT / "hmi/firmware"


class LvglFontConfigTests(unittest.TestCase):
    def test_used_montserrat_sizes_are_enabled(self):
        used = set()
        for source in (FW / "components").rglob("*.c"):
            used |= set(re.findall(r"lv_font_montserrat_(\d+)", source.read_text(encoding="utf-8")))
        self.assertTrue(used)
        enabled = set(re.findall(r"^CONFIG_LV_FONT_MONTSERRAT_(\d+)=y$",
                                 (FW / "sdkconfig.defaults").read_text(), re.MULTILINE))
        self.assertEqual(sorted(used - enabled, key=int), [])
        self.assertTrue({"8", "10", "12", "14", "18", "20", "22"} <= used)


if __name__ == "__main__":
    unittest.main()
