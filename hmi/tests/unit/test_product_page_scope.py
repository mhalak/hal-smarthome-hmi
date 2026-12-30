"""Base builds have three pages. Live and integration also enable Water."""
from pathlib import Path
import itertools
import os
import re
import shlex
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
GUI = ROOT / "hmi/firmware/components/application/gui_framework"
FLAGS = ("WATER", "HEATING", "VRF")


class ProductPageScopeTests(unittest.TestCase):
    def test_default_config(self):
        kconfig = (ROOT / "hmi/firmware/main/Kconfig.projbuild").read_text()
        for flag in FLAGS:
            match = re.search(rf"^config HMI_ENABLE_{flag}\n(.*?)(?=^config |^endmenu)", kconfig, re.M | re.S)
            self.assertIsNotNone(match, flag)
            self.assertEqual(re.findall(r"^\s*default (.+)$", match[1], re.M), ["n"])
            for path in (ROOT / "hmi/firmware").glob("sdkconfig*.defaults"):
                expected = flag == "WATER" and path.name in (
                    "sdkconfig.live.defaults", "sdkconfig.integration.defaults")
                self.assertEqual(f"CONFIG_HMI_ENABLE_{flag}=y" in path.read_text().splitlines(),
                                 expected, (path.name, flag))

    def test_registry_all_flag_combinations(self):
        source = (GUI / "product_ui.c").read_text()
        # Preprocess the real registry and constructors without target-only headers.
        source = re.sub(r'^#include "(?!hmi_page_scope.h")[^"]+"\s*$', "", source, flags=re.M)
        cc = shlex.split(os.environ.get("CC", "cc"))
        for flags in itertools.product((0, 1), repeat=3):
            with self.subTest(flags=flags):
                cmd = cc + ["-E", "-P", "-x", "c", "-I", str(GUI)]
                cmd += [f"-DCONFIG_HMI_ENABLE_{name}={enabled}" for name, enabled in zip(FLAGS, flags)]
                output = subprocess.run(cmd + ["-"], input=source, text=True, capture_output=True, check=True).stdout
                registry = re.search(r"dashboard_contexts\[VIEW_COUNT\]\s*=\s*\{(.*?)\};", output, re.S)[1]
                expected = ["energy"] + [name.lower() for name, enabled in zip(FLAGS, flags) if enabled] + ["cabinet", "diagnostics"]
                self.assertEqual(re.findall(r'"([a-z]+)"', registry), expected)
                for name, enabled in zip(FLAGS, flags):
                    self.assertEqual(bool(re.search(rf"static void {name.lower()}_view\(", output)), bool(enabled))
                self.assertEqual("create_zone_screen();" in output, bool(flags[1] or flags[2]))
                self.assertEqual("indoor_zone_shared_render(" in output, bool(flags[1] or flags[2]))
                # Check enum indices are contiguous and match the registry.
                check = '#include "hmi_page_scope.h"\n'
                for index, name in enumerate(expected):
                    check += f'_Static_assert({name.upper()}_PAGE == {index}, "page index");\n'
                check += f'_Static_assert(VIEW_COUNT == {len(expected)}, "page count");\n'
                subprocess.run(cc + ["-std=c11", "-fsyntax-only", "-x", "c", "-I", str(GUI)] +
                               [f"-DCONFIG_HMI_ENABLE_{name}={enabled}" for name, enabled in zip(FLAGS, flags)] +
                               ["-"], input=check, text=True, capture_output=True, check=True)
        preview = (ROOT / "hmi/preview/energy_preview.c").read_text()
        self.assertIn("VIEW_COUNT, &actions", preview)
