"""Every firmware variant is compiled for speed, with assertions kept.

LVGL renders in software, so the debug optimization level (-Og) made each
display refresh several times slower on the device (#96).
"""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[3]
FW = ROOT / "hmi/firmware"
LEVELS = ("DEBUG", "SIZE", "PERF", "NONE")


def resolved_defaults(variant):
    files = [FW / "sdkconfig.defaults"]
    if variant != "production":
        files.append(FW / f"sdkconfig.{variant}.defaults")
    config = {}
    for path in files:
        for line in path.read_text().splitlines():
            if line.startswith("CONFIG_"):
                key, value = line.split("=", 1)
                config[key] = value
    return config


class BuildOptimizationConfigTests(unittest.TestCase):
    def test_all_variants_compile_for_speed(self):
        for variant in ("production", "bench", "hwtest", "live", "integration"):
            with self.subTest(variant=variant):
                config = resolved_defaults(variant)
                chosen = [level for level in LEVELS
                          if config.get(f"CONFIG_COMPILER_OPTIMIZATION_{level}") == "y"]
                self.assertEqual(chosen, ["PERF"])

    def test_assertions_stay_enabled(self):
        for variant in ("production", "bench", "hwtest", "live", "integration"):
            with self.subTest(variant=variant):
                config = resolved_defaults(variant)
                self.assertNotIn("CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_DISABLE", config)
                self.assertNotIn("CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_SILENT", config)


if __name__ == "__main__":
    unittest.main()
