"""Run the actual driver event handlers with a deterministic clock and simulated SDK."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

COMM = Path(__file__).resolve().parents[2] / "firmware/components/communication"


class LinkRecovery(unittest.TestCase):
    def test_driver_faults(self):
        driver = (COMM / "esp/comm_mqtt_driver.c").read_text(encoding="utf-8")
        service = (COMM / "esp/comm_service.c").read_text(encoding="utf-8")
        session = (COMM / "src/communication_mqtt_session.cpp").read_text(encoding="utf-8")
        delay = session.split("uint32_t comm_mqtt_reconnect_delay_ms", 1)[1].split("\n}", 1)[0]
        events = driver.split("/* Station recovery", 1)[1].split("comm_error_t comm_mqtt_driver_start", 1)[0]
        policy = "uint32_t comm_mqtt_reconnect_delay_ms" + delay + "\n}\n/* Station recovery" + events
        self.assertIn("comm_mqtt_driver_tick();", service.split("static void tick_cb", 1)[1].split("\n}", 1)[0])
        self.assertIn("esp_event_handler_register(COMM_RETRY_EVENT", driver)
        self.assertIn("esp_event_handler_unregister(COMM_RETRY_EVENT", driver)
        self.assertNotIn("wifi_retry_cb", driver)
        self.assertIn("atomic_exchange(&s_radio_busy", driver.split("int comm_service_wifi_scan(", 1)[1])
        self.assertIn("start_initial_radio() != ESP_OK", driver)
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            (out / "handlers.inc").write_text(policy)
            exe = out / "recovery.exe"
            subprocess.run(shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(out),
                str(Path(__file__).with_name("communication") / "link_recovery.c"),
                "-o", str(exe)], check=True)
            for case in range(1, 47):
                with self.subTest(case=case):
                    subprocess.run([exe, str(case)], check=True)
