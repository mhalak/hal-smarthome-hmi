"""The live Wi-Fi station keeps its radio awake unless power save is chosen.

With the default modem sleep the radio wakes and sleeps on every beacon. In the
13 MHz A/B run of #109 the operator saw the panel flicker while LVGL drew no
frames, at the time of a Wi-Fi beacon timeout. Turning power save off is the
A/B candidate for that link; it stays a build option so the change can be
reverted without a code change.
"""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[3]
FW = ROOT / "hmi/firmware"
KCONFIG = FW / "components/communication/Kconfig.projbuild"
DRIVER = FW / "components/communication/esp/comm_mqtt_driver.c"


def kconfig_entry(name):
    text = KCONFIG.read_text()
    match = re.search(rf"^config {name}\n(.*?)(?=^config |^endmenu)", text, re.S | re.M)
    return match.group(1) if match else None


def start_function_body():
    text = DRIVER.read_text()
    start = text.index("esp_wifi_start() != ESP_OK) goto fail;")
    end = text.index("fail:", start)
    return text[start:end]


class WifiPowerSaveConfigTests(unittest.TestCase):
    def test_power_save_is_a_build_option_that_defaults_to_off(self):
        entry = kconfig_entry("HMI_WIFI_POWER_SAVE")
        self.assertIsNotNone(entry, "HMI_WIFI_POWER_SAVE missing from the communication Kconfig")
        self.assertRegex(entry, r"^\s+bool ", )
        self.assertRegex(entry, r"depends on HMI_COMM_ENABLE")
        self.assertRegex(entry, r"default n\b")

    def test_no_variant_turns_power_save_back_on(self):
        for path in FW.glob("sdkconfig*.defaults"):
            self.assertNotIn("CONFIG_HMI_WIFI_POWER_SAVE=y", path.read_text(), path.name)

    def test_station_disables_power_save_after_start(self):
        body = start_function_body()
        guarded = re.search(
            r"#if !CONFIG_HMI_WIFI_POWER_SAVE\s*\n(.*?)#endif", body, re.S)
        self.assertIsNotNone(guarded, "power-save call must follow esp_wifi_start() under the option")
        self.assertIn("esp_wifi_set_ps(WIFI_PS_NONE)", guarded.group(1))

    def test_power_save_failure_does_not_stop_wifi(self):
        guarded = re.search(r"#if !CONFIG_HMI_WIFI_POWER_SAVE\s*\n(.*?)#endif",
                            start_function_body(), re.S).group(1)
        self.assertNotIn("goto fail", guarded)


if __name__ == "__main__":
    unittest.main()
