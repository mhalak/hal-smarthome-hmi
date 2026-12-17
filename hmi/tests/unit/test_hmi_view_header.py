"""Header page icons: coloured per page, fixed slots with persistent captions."""
from pathlib import Path
import os
import re
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
GUI = ROOT / "hmi/firmware/components/application/gui_framework"


def array_entries(source, name):
    body = re.search(name + r"\[VIEW_COUNT\]\s*=\s*\{(.*?)\};", source, re.S).group(1)
    return dict(re.findall(r"\[(\w+_PAGE)\]\s*=\s*([^,\n]+)", body))


class ViewHeaderTests(unittest.TestCase):
    def setUp(self):
        self.header = (GUI / "hmi_view_header.c").read_text(encoding="utf-8")
        self.product = (GUI / "product_ui.c").read_text(encoding="utf-8")

    def test_wifi_levels(self):
        src = r"""
#include "hmi_wifi_level.h"
#include <assert.h>
int main(void) {
    assert(hmi_wifi_level(HMI_WIFI_STRONG, false, true, -50) == HMI_WIFI_HIDDEN);
    assert(hmi_wifi_level(HMI_WIFI_STRONG, true, false, -50) == HMI_WIFI_OFFLINE);
    const int invalid[] = {0, 1, -128, -1000};
    for (unsigned i=0; i<4; ++i)
        assert(hmi_wifi_level(HMI_WIFI_STRONG, true, true, invalid[i]) == HMI_WIFI_UNKNOWN);
    const int cut[] = {-80, -70, -60};
    for (int i=0; i<3; ++i) {
        hmi_wifi_level_t low=(hmi_wifi_level_t)(HMI_WIFI_WEAK+i);
        hmi_wifi_level_t high=(hmi_wifi_level_t)(low+1);
        assert(hmi_wifi_level(HMI_WIFI_UNKNOWN, true, true, cut[i]-1) == low);
        assert(hmi_wifi_level(HMI_WIFI_OFFLINE, true, true, cut[i]) == high);
        assert(hmi_wifi_level(low, true, true, cut[i]+1) == low);
        assert(hmi_wifi_level(low, true, true, cut[i]+2) == high);
        assert(hmi_wifi_level(high, true, true, cut[i]-1) == high);
        assert(hmi_wifi_level(high, true, true, cut[i]-2) == low);
    }
    assert(hmi_wifi_level(HMI_WIFI_WEAK, true, true, -45) == HMI_WIFI_STRONG);
    assert(hmi_wifi_level(HMI_WIFI_STRONG, true, true, -90) == HMI_WIFI_WEAK);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "wifi.c"
            path.write_text(src)
            exe = path.with_suffix(".exe")
            subprocess.run(shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(GUI), str(path), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

    def test_every_page_icon_has_a_distinct_colour(self):
        icons = array_entries(self.product, "view_icons")
        colours = array_entries(self.product, "view_colors")
        self.assertEqual(set(icons), set(colours))
        values = [int(v.strip(), 16) for v in colours.values()]
        self.assertEqual(len(values), len(set(values)))
        self.assertIn(".page_colors = view_colors", self.product)

    def test_labels_and_illustrations_for_every_page(self):
        self.assertIn("lv_image_set_src", self.header)
        self.assertIn("selected ? TEXT : DIM", self.header)
        self.assertIn("lv_color_hex(color)", self.header)
        self.assertIn("const int32_t slot = 80", self.header)
        self.assertEqual(len(array_entries(self.product, "view_icons")), 6)

    def test_selected_page_has_a_lighter_frame(self):
        bg = int(re.search(r"HEADER_BG\s*=\s*0x([0-9A-Fa-f]{6})", self.header).group(1), 16)
        frame = int(re.search(r"SELECTED_BG\s*=\s*0x([0-9A-Fa-f]{6})", self.header).group(1), 16)
        border = int(re.search(r"SELECTED_BORDER\s*=\s*0x([0-9A-Fa-f]{6})", self.header).group(1), 16)
        luma = lambda c: sum((c >> s) & 0xFF for s in (16, 8, 0))
        self.assertLess(luma(bg), luma(frame))
        self.assertLess(luma(frame), luma(border))


if __name__ == "__main__":
    unittest.main()
