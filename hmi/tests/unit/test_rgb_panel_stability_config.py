"""RGB bounce refills must wait for the PSRAM cache during flash operations.

The S3 panic at the history checkpoint reached lcd_rgb_panel_fill_bounce_buffer
from the GDMA ISR while spi_flash_op_block_func was active. Both EOF and VSYNC
can copy the framebuffer. Keep the VSYNC restart for missed refills (#96).
"""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[3]
FW = ROOT / "hmi/firmware"
REQUIRED = (
    "CONFIG_SPIRAM_XIP_FROM_PSRAM",
    "CONFIG_LCD_RGB_RESTART_IN_VSYNC",
)
DEFERRED = ("CONFIG_LCD_RGB_ISR_IRAM_SAFE", "CONFIG_GDMA_ISR_IRAM_SAFE")


def resolved_defaults(variant):
    files = [FW / "sdkconfig.defaults"]
    if variant != "production":
        files.append(FW / f"sdkconfig.{variant}.defaults")
    config = {}
    for path in files:
        for line in path.read_text().splitlines():
            line = line.strip()
            if line.startswith("CONFIG_"):
                key, value = line.split("=", 1)
                config[key] = value
            elif line.startswith("# CONFIG_") and line.endswith(" is not set"):
                config[line[2:-len(" is not set")]] = "n"
    return config


class RgbPanelStabilityConfigTests(unittest.TestCase):
    def test_all_variants_defer_psram_access_and_restart_on_vsync(self):
        for variant in ("production", "bench", "hwtest", "live", "integration"):
            config = resolved_defaults(variant)
            for key in REQUIRED:
                with self.subTest(variant=variant, key=key):
                    self.assertEqual(config.get(key), "y")
            for key in DEFERRED:
                with self.subTest(variant=variant, key=key):
                    self.assertEqual(config.get(key), "n")


if __name__ == "__main__":
    unittest.main()
