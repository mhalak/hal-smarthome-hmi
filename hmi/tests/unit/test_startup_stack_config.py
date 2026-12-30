"""Startup UI creation runs on the ESP-IDF main task, not the LVGL task."""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[3]
FW = ROOT / "hmi/firmware"


class StartupStackConfigTests(unittest.TestCase):
    def test_all_variants_reserve_startup_stack_and_keep_canary(self):
        for variant in ("production", "bench", "hwtest", "live", "integration"):
            with self.subTest(variant=variant):
                files = [FW / "sdkconfig.defaults"]
                if variant != "production":
                    files.append(FW / f"sdkconfig.{variant}.defaults")
                config = {}
                for path in files:
                    for line in path.read_text().splitlines():
                        if line.startswith("CONFIG_"):
                            key, value = line.split("=", 1)
                            config[key] = value
                self.assertGreaterEqual(int(config.get("CONFIG_ESP_MAIN_TASK_STACK_SIZE", "0")), 12288)
                self.assertEqual(config.get("CONFIG_FREERTOS_CHECK_STACKOVERFLOW_CANARY"), "y")
