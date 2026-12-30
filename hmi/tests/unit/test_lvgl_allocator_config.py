"""The product uses ESP-IDF malloc (including PSRAM), not a fixed LVGL pool."""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[3]


class LvglAllocatorConfigTests(unittest.TestCase):
    def test_all_variants_keep_shared_allocator(self):
        fw = ROOT / "hmi/firmware"
        required = {
            "CONFIG_LV_USE_CLIB_MALLOC": "y",
            "CONFIG_SPIRAM": "y",
            "CONFIG_SPIRAM_USE_MALLOC": "y",
            "CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY": "y",
            "CONFIG_LV_USE_ASSERT_MALLOC": "y",
        }
        common = {}
        for line in (fw / "sdkconfig.defaults").read_text().splitlines():
            if line.startswith("CONFIG_"):
                key, value = line.split("=", 1)
                common[key] = value
        for variant in ("production", "bench", "hwtest", "live", "integration"):
            with self.subTest(variant=variant):
                config = common.copy()
                if variant != "production":
                    for line in (fw / f"sdkconfig.{variant}.defaults").read_text().splitlines():
                        if line.startswith("CONFIG_"):
                            key, value = line.split("=", 1)
                            config[key] = value
                for key, value in required.items():
                    self.assertEqual(config.get(key), value, key)
                self.assertNotEqual(config.get("CONFIG_LV_USE_BUILTIN_MALLOC"), "y")
