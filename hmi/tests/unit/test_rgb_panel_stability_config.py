"""Every firmware variant keeps the RGB panel fed while the flash is written.

The panel reads its frames from PSRAM through bounce buffers. A flash write
(NVS, Wi-Fi settings, the saved energy chart) disables the cache, so the
bounce buffers miss their refill and parts of the picture shift for a frame
(#96, owner video of 19369fa). Running code and read-only data from PSRAM
keeps the cache usable during flash writes, the IRAM-safe ISR keeps refilling
then, and restarting the DMA in every vertical blank ends any desync at the
next frame.
"""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[3]
FW = ROOT / "hmi/firmware"
REQUIRED = (
    "CONFIG_SPIRAM_XIP_FROM_PSRAM",
    "CONFIG_LCD_RGB_ISR_IRAM_SAFE",
    "CONFIG_LCD_RGB_RESTART_IN_VSYNC",
)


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
    def test_all_variants_keep_the_panel_fed_during_flash_writes(self):
        for variant in ("production", "bench", "hwtest", "live"):
            config = resolved_defaults(variant)
            for key in REQUIRED:
                with self.subTest(variant=variant, key=key):
                    self.assertEqual(config.get(key), "y")


if __name__ == "__main__":
    unittest.main()
