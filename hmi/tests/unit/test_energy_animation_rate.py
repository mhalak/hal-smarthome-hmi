"""Build-selectable Energy animation rate (#116)."""
from pathlib import Path
import re
import unittest

FW = Path(__file__).resolve().parents[2] / "firmware"
ENERGY = FW / "components/application/energy/energy_overview.c"
KCONFIG = FW / "main/Kconfig.projbuild"
RUNBOOK = Path(__file__).resolve().parents[2] / "docs/runbooks/performance_capture.md"


def kconfig_symbol(name):
    text = KCONFIG.read_text(encoding="utf-8")
    match = re.search(rf"^config {name}\n((?:[ \t]+.*\n|\n)*?)(?=^\S)", text + "\nend\n", re.M)
    assert match, name
    return match.group(1)


class EnergyAnimationRateTests(unittest.TestCase):
    def test_default_stays_10_hz_and_range_is_bounded(self):
        body = kconfig_symbol("HMI_ENERGY_ANIMATION_PERIOD_MS")
        self.assertIn("int ", body)
        self.assertRegex(body, r"default 100\b")           # 10 Hz until matched hardware evidence
        self.assertRegex(body, r"range 20 1000\b")         # never a busy loop, never slower than 1 Hz
        self.assertIn("rollback", body.lower())

    def test_period_comes_from_the_build_setting(self):
        source = ENERGY.read_text(encoding="utf-8")
        self.assertIn("lv_timer_create(animate_flow,CONFIG_HMI_ENERGY_ANIMATION_PERIOD_MS,NULL)", source)
        self.assertNotIn("lv_timer_create(animate_flow,100,", source)
        # The live reading period is a separate setting and stays at 1 s.
        live = (FW / "components/application/energy/energy_live.c").read_text(encoding="utf-8")
        self.assertIn("ENERGY_LIVE_PERIOD_MS=1000", live)

    def test_profiles_opt_into_the_measured_period(self):
        for path in FW.glob("sdkconfig*.defaults"):
            text = path.read_text()
            if path.name in ("sdkconfig.live.defaults", "sdkconfig.valve.defaults", "sdkconfig.integration.defaults"):
                self.assertEqual(re.findall(r"^CONFIG_HMI_ENERGY_ANIMATION_PERIOD_MS=(.*)$", text, re.M), ["25"])
            else:
                self.assertNotIn("HMI_ENERGY_ANIMATION_PERIOD_MS", text, path.name)
            self.assertNotIn("CONFIG_LV_DEF_REFR_PERIOD=", text, path.name)
        self.assertIn("CONFIG_HMI_ENERGY_ANIMATION_PERIOD_MS", RUNBOOK.read_text(encoding="utf-8"))

    def test_only_the_display_timer_changes_before_adapter_start(self):
        port = (FW / "components/graphics/graphics_port.c").read_text()
        guard = "#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE) && CONFIG_HMI_ENERGY_ANIMATION_PERIOD_MS == 25"
        block = port.split(guard)[-1].split("#endif")[0]
        self.assertIn(guard, port)
        self.assertIn("lv_display_get_refr_timer(display)", block)
        self.assertIn("lv_timer_set_period(refresh,5)", block)
        self.assertLess(port.index(guard), port.index("esp_lv_adapter_start()"))
