"""Header page icons: coloured per page, selected icon doubled and framed."""
from pathlib import Path
import re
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

    def test_every_page_icon_has_a_distinct_colour(self):
        icons = array_entries(self.product, "view_icons")
        colours = array_entries(self.product, "view_colors")
        self.assertEqual(set(icons), set(colours))
        values = [int(v.strip(), 16) for v in colours.values()]
        self.assertEqual(len(values), len(set(values)))
        self.assertIn(".page_colors = view_colors", self.product)

    def test_selected_icon_is_twice_the_unselected_size(self):
        selected = int(re.search(r"SELECTED_ICON_FONT\s+&lv_font_montserrat_(\d+)", self.header).group(1))
        normal = int(re.search(r"ICON_FONT\s+&lv_font_montserrat_(\d+)", self.header).group(1))
        self.assertEqual(selected, 2 * normal)

    def test_selected_page_has_a_lighter_frame(self):
        bg = int(re.search(r"HEADER_BG\s*=\s*0x([0-9A-Fa-f]{6})", self.header).group(1), 16)
        frame = int(re.search(r"SELECTED_BG\s*=\s*0x([0-9A-Fa-f]{6})", self.header).group(1), 16)
        border = int(re.search(r"SELECTED_BORDER\s*=\s*0x([0-9A-Fa-f]{6})", self.header).group(1), 16)
        luma = lambda c: sum((c >> s) & 0xFF for s in (16, 8, 0))
        self.assertLess(luma(bg), luma(frame))
        self.assertLess(luma(frame), luma(border))


if __name__ == "__main__":
    unittest.main()
