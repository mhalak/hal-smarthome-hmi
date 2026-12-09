"""Display buffering is selectable; the hardware-verified mode stays the default.

Triple partial buffering copies almost the whole 800 x 480 frame between
PSRAM framebuffers after every refresh. Double direct buffering syncs only the
redrawn areas (#96). It becomes the default only after it is measured and
checked on the board.
"""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[3]
FW = ROOT / "hmi/firmware"


class DisplayBufferingConfigTests(unittest.TestCase):
    def test_kconfig_offers_both_modes_and_keeps_triple_partial_default(self):
        text = (FW / "main/Kconfig.projbuild").read_text()
        choice = re.search(r"choice HMI_DISPLAY_BUFFERING\n(.*?)endchoice", text, re.S)
        self.assertIsNotNone(choice)
        body = choice.group(1)
        self.assertIn("default HMI_DISPLAY_BUFFERING_TRIPLE_PARTIAL", body)
        self.assertIn("config HMI_DISPLAY_BUFFERING_TRIPLE_PARTIAL", body)
        self.assertIn("config HMI_DISPLAY_BUFFERING_DOUBLE_DIRECT", body)

    def test_no_variant_selects_the_unverified_mode(self):
        for path in FW.glob("sdkconfig*.defaults"):
            with self.subTest(path=path.name):
                self.assertNotIn("CONFIG_HMI_DISPLAY_BUFFERING_DOUBLE_DIRECT=y", path.read_text())

    def test_graphics_port_maps_the_choice(self):
        text = (FW / "components/graphics/graphics_port.c").read_text()
        self.assertRegex(text, r"#if CONFIG_HMI_DISPLAY_BUFFERING_DOUBLE_DIRECT\s+"
                               r"#define HMI_TEAR_MODE ESP_LV_ADAPTER_TEAR_AVOID_MODE_DOUBLE_DIRECT\s+"
                               r"#else\s+"
                               r"#define HMI_TEAR_MODE ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL")
        self.assertIn("tear_mode=HMI_TEAR_MODE", text)
        self.assertNotIn("ESP_LV_ADAPTER_TEAR_AVOID_MODE_DEFAULT_RGB", text)
        # The display registration must use the same mode as the panel's framebuffer count.
        self.assertIn("display_config.tear_avoid_mode=tear_mode", text)


if __name__ == "__main__":
    unittest.main()
