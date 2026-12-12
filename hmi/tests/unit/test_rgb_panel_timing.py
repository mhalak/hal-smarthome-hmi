"""RGB panel timing for the drift A/B test.

The pixel clock is a build option so the hardware A/B steps (13, 12, 10 MHz)
need no source change; the first candidate lowers it from 16 to 13 MHz and
keeps every other timing. The bounce buffer size is passed to ESP-IDF in
pixels; the old macro computed bytes, which silently doubled the intended
10 lines to 20. The value stays 20 lines here (16000 pixels), now stated in
pixels, so this candidate changes only the clock.
"""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[3]
FW = ROOT / "hmi/firmware"
PORT_H = FW / "components/bsp/display_touch/waveshare_rgb_lcd_port.h"
PORT_C = FW / "components/bsp/display_touch/waveshare_rgb_lcd_port.c"
KCONFIG = FW / "main/Kconfig.projbuild"


def macro(name):
    match = re.search(rf"#define\s+{name}\s+(.+)", PORT_H.read_text())
    if not match:
        raise AssertionError(f"{name} not defined")
    return match.group(1).strip()


def kconfig_entry(name):
    text = KCONFIG.read_text()
    match = re.search(rf"^config {name}\n(.*?)(?=^\S)", text, re.S | re.M)
    if not match:
        raise AssertionError(f"{name} not in Kconfig")
    return match.group(1)


class PixelClock(unittest.TestCase):
    def test_option_defaults_to_13_mhz_within_the_tested_range(self):
        entry = kconfig_entry("HMI_LCD_PIXEL_CLOCK_MHZ")
        self.assertRegex(entry, r"^\s+int ")
        self.assertRegex(entry, r"\n\s+range 10 16\n")
        self.assertRegex(entry, r"\n\s+default 13\n")

    def test_driver_uses_the_option(self):
        self.assertEqual(macro("EXAMPLE_LCD_PIXEL_CLOCK_HZ"),
                         "(CONFIG_HMI_LCD_PIXEL_CLOCK_MHZ * 1000 * 1000)")
        self.assertIn('#include "sdkconfig.h"', PORT_H.read_text())
        self.assertIn(".pclk_hz = EXAMPLE_LCD_PIXEL_CLOCK_HZ", PORT_C.read_text())

    def test_no_variant_overrides_the_clock(self):
        for path in FW.glob("sdkconfig*.defaults"):
            with self.subTest(path=path.name):
                self.assertNotIn("CONFIG_HMI_LCD_PIXEL_CLOCK_MHZ", path.read_text())

    def test_other_timings_are_unchanged(self):
        text = PORT_C.read_text()
        for field, value in (("hsync_pulse_width", 4), ("hsync_back_porch", 8),
                             ("hsync_front_porch", 8), ("vsync_pulse_width", 4),
                             ("vsync_back_porch", 8), ("vsync_front_porch", 8)):
            with self.subTest(field=field):
                self.assertRegex(text, rf"\.{field} = {value},")


class BounceBuffer(unittest.TestCase):
    def test_size_is_given_in_pixels_and_keeps_twenty_lines(self):
        self.assertEqual(macro("EXAMPLE_RGB_BOUNCE_LINES"), "(20)")
        self.assertEqual(macro("EXAMPLE_RGB_BOUNCE_BUFFER_SIZE_PX"),
                         "(EXAMPLE_LCD_H_RES * EXAMPLE_RGB_BOUNCE_LINES)")
        self.assertIn(".bounce_buffer_size_px = EXAMPLE_RGB_BOUNCE_BUFFER_SIZE_PX,",
                      PORT_C.read_text())

    def test_frame_is_a_whole_number_of_bounce_buffers(self):
        # ESP-IDF rejects a frame that is not a multiple of the bounce buffer.
        self.assertEqual((800 * 480) % (800 * 20), 0)


if __name__ == "__main__":
    unittest.main()
