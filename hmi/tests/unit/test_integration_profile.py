"""Verify the resolved panel build, including definitions outside Kconfig."""
from pathlib import Path
import sys
import unittest

HMI = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(HMI / "scripts"))

from check_integration_profile import check_profile  # noqa: E402


class IntegrationProfileTests(unittest.TestCase):
    def setUp(self):
        defaults = HMI / "firmware/sdkconfig.integration.defaults"
        self.config = defaults.read_text() + (
            "\nCONFIG_HMI_PANEL_DEV_REQUEST_ONLY=y\nCONFIG_HMI_DISPLAY_BUFFERING_DOUBLE_DIRECT=y\n")
        self.commands = [
            {"file": "/src/comm_mqtt_driver.c", "command": r'cc -DHMI_CABINET_CONTROL=1 '
             r'-DHMI_CABINET_MQTT_COMMANDS=1 -DHMI_DISPLAY_AREA=\"ci_zone\" '
             r'-DHMI_CABINET_ROUTES_FILE=\"/ci-fixtures/routes.inc\"'},
            {"file": "system_manager.c", "command": "cc -DHMI_CABINET_CONTROL=1"},
            {"file": "cabinet_overview.c", "command": r'cc -DHMI_CABINET_FILE=\"/ci-fixtures/cabinet.inc\"'},
            {"file": "water_overview.c", "command": r'cc -DHMI_WATER_FIRST_STAMP=\"202601151200\" '
             r'-DHMI_WATER_FIRST_LITRES=0 -DHMI_WATER_SETPOINT_BAR=2 -DHMI_WATER_FILTER_1=\"TestA\" '
             r'-DHMI_WATER_FILTER_2=\"TestB\" -DHMI_WATER_FILTER_3=\"TestC\"'},
            {"file": "ha_action.c", "command": "cc"},
        ]

    def test_synthetic_profile(self):
        check_profile(self.config, self.commands)

    def test_rejects_dropped_options_and_non_fixture_broker(self):
        for config in (self.config.replace("HMI_PANEL_DEV_REQUEST_ONLY=y", "HMI_PANEL_DEV_REQUEST_ONLY=n"),
                       self.config.replace("demo.invalid", "other.invalid"),
                       self.config + "CONFIG_HMI_LIVE_TELEMETRY_ONLY=y\n"):
            with self.assertRaises(ValueError):
                check_profile(config, self.commands)

    def test_each_component_must_be_compiled_with_its_own_definitions(self):
        for entry in self.commands:
            with self.subTest(source=entry["file"]), self.assertRaises(ValueError):
                check_profile(self.config, [c for c in self.commands if c != entry])
        self.commands[0]["command"] = self.commands[0]["command"].replace("ci_zone", "")
        with self.assertRaisesRegex(ValueError, "HMI_DISPLAY_AREA"):
            check_profile(self.config, self.commands)
