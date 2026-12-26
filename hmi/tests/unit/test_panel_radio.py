"""Exercise the panel radio diagnostics and the station association policy."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ESP = Path(__file__).resolve().parents[2] / "firmware/components/communication/esp"


class PanelRadio(unittest.TestCase):
    def test_multiple_access_points(self):
        driver = (ESP / "comm_mqtt_driver.c").read_text()
        setup = driver.split("wifi_config_t wc;", 1)[1].split("esp_wifi_set_config(", 1)[0]
        self.assertIn("wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;", setup)
        self.assertIn("wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;", setup)
        self.assertIn("WIFI_AUTH_WPA2_PSK", setup)
        self.assertNotIn("bssid_set", setup)
        self.assertNotIn("esp_wifi_scan_start", driver.split("static void scan_wifi_task", 1)[0])

    def test_recovery_counters_in_periodic_log(self):
        driver = (ESP / "comm_mqtt_driver.c").read_text()
        log = driver.split('ESP_LOGI(TAG, "HMI_NET wifi=', 1)[1].split(");", 1)[0]
        for field in ("wifi_loss_s", "loss_reason", "join_reason", "radio_restarts", "radio_try_s"):
            self.assertIn(field+"=", log)
        self.assertNotIn("ssid", log.lower())

    def test_receive_intervals(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "radio.exe"
            subprocess.run(shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(ESP),
                str(Path(__file__).with_name("communication") / "radio.c"),
                "-o", str(exe)], check=True)
            subprocess.run([exe], check=True)

    def test_station_and_sampling(self):
        driver = (ESP / "comm_mqtt_driver.c").read_text()
        service = (ESP / "comm_service.c").read_text()
        start = driver.split("id == WIFI_EVENT_STA_START) {", 1)[1].split("} else if", 1)[0]
        self.assertEqual(start.count("station_started();"), 1)
        joined = driver.split("static void station_started(void)", 1)[1].split("\n}", 1)[0]
        self.assertNotIn("esp_wifi_set_bandwidth", start + joined)
        self.assertEqual((start + joined).count("esp_wifi_connect()"), 1)
        init = driver.split("comm_error_t comm_mqtt_driver_start(", 1)[1].split("fail:", 1)[0]
        self.assertIn("esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW_HT20)", init)
        self.assertLess(init.index("esp_wifi_set_config"), init.index("esp_wifi_set_bandwidth"))
        self.assertLess(init.index("esp_wifi_set_bandwidth"), init.index("start_initial_radio()"))
        boot = driver.split("static esp_err_t start_initial_radio(void)", 1)[1].split("\n}", 1)[0]
        self.assertEqual(boot.count("esp_wifi_start()"), 1)
        self.assertIn("esp_wifi_set_ps(WIFI_PS_NONE)", driver)
        data = driver.split("case MQTT_EVENT_DATA:", 1)[1].split("case MQTT_EVENT_DISCONNECTED:", 1)[0]
        self.assertLess(data.index("COMM_MQTT_FRAG_MESSAGE"), data.index("comm_rx_note("))
        self.assertIn("msg.retained", data.split("comm_rx_note(", 1)[1].split(";", 1)[0])
        self.assertIn("comm_rx_reset(", driver.split("static void session_lost(", 1)[1].split("}", 1)[0])
        sample = driver.split("int32_t comm_mqtt_driver_rssi(void)", 1)[1].split("static void session_lost", 1)[0]
        for name in ("esp_wifi_get_channel", "esp_wifi_get_bandwidth", "esp_wifi_sta_get_rssi"):
            self.assertLess(sample.index("comm_service_unlock();", sample.index("s_next_rssi_ms =")), sample.index(name))
            self.assertLess(sample.index(name), sample.index("if (generation != s_wifi_generation)"))
        self.assertLess(sample.rindex("comm_service_unlock();"), sample.index("HMI_NET "))
        self.assertIn("s_next_rssi_ms = now + 5000", sample)
        diag = service.split("void comm_service_diagnostics(", 1)[1].split("\n}", 1)[0]
        self.assertLess(diag.index("comm_mqtt_driver_rssi()"),diag.index("xSemaphoreTake"))
        self.assertLess(diag.index("xSemaphoreTake"),diag.index("comm_mqtt_driver_link_stats(out)"))
        self.assertLess(diag.index("comm_mqtt_driver_link_stats(out)"),diag.index("xSemaphoreGive"))
