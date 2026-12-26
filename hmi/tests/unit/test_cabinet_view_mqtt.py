"""Exercise MQTT telemetry and commissioned events using only in-memory test doubles."""
import os
from pathlib import Path
import shlex
import subprocess as sp
import tempfile
import unittest

UNIT = Path(__file__).resolve().parent
COMP = UNIT.parents[1] / "firmware/components"
COMM = COMP / "communication"
GMR = COMP / "gmr"


def event_source(driver, commissioned=False):
    start = driver.index("static void session_lost(bool wifi_lost, int reason)\n{")
    end = driver.index("static bool mqtt_create(void)", start)
    events = driver[start:end]
    first = driver.index("enum { CAB_VIEW_EVENT=")
    last = driver.index("\n}\n", driver.index("static void publish_view(", first)) + 3
    if commissioned:
        block = driver.index("#define GATEWAY_STATE ")
        stop = driver.index("static void valve_status(", block)
        events = driver[block:stop] + events
    config = driver.index("    if(s_client_id[0] &&")
    done = driver.index("    esp_mqtt_client_config_t cfg", config)
    init = "static void configure_topics(const char *s_client_id)\n{\n" + driver[config:done] + "}\n"
    tick = driver.index("static void cabinet_view_tick(void)")
    until = driver.index("\n}\n", tick) + 3
    return driver[first:last] + events + init + driver[tick:until]


class CabinetViewMQTT(unittest.TestCase):
    def test_handler(self):
        self.exercise_handler(False)

    def test_commissioned_handler(self):
        self.exercise_handler(True)

    def exercise_handler(self, commissioned):
        driver = (COMM / "esp/comm_mqtt_driver.c").read_text(encoding="utf-8")
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            (folder / "mqtt_events.inc").write_text(event_source(driver, commissioned), encoding="utf-8")
            cc = shlex.split(os.environ.get("CC", "cc"))
            cxx = shlex.split(os.environ.get("CXX", "c++"))
            flags = ["-Wall", "-Wextra", "-Werror", "-pedantic", "-UNDEBUG",
                     "-fsanitize=undefined", "-fno-sanitize-recover=undefined",
                     f"-DCONFIG_MQTT_EVENT_QUEUE_SIZE={6 if commissioned else 4}", "-DHMI_WATER_LIVE=1", "-DHMI_PRESENCE_LIVE=1", '-DHMI_DISPLAY_AREA="test_zone"',
                     "-I", str(COMM / "include"), "-I", str(COMM / "src"),
                     "-I", str(COMM / "esp"), "-I", str(GMR / "include"), "-I", str(folder)]
            if commissioned:
                flags += ["-DHMI_CABINET_CONTROL=1", "-I", str(UNIT / "communication"),
                          "-DCONFIG_HMI_GATEWAY_VALVE=1", "-DCONFIG_HMI_PANEL_DEV_REQUEST_ONLY=1",
                          "-DHMI_CABINET_MQTT_COMMANDS=1", '-DHMI_CABINET_ROUTES_FILE="test_routes.inc"',
                          '-DCONFIG_HMI_PANEL_DEV_USER="demo"', '-DCONFIG_HMI_GATEWAY_BROKER="mqtt://demo.invalid"',
                          '-DCONFIG_HMI_GATEWAY_VALVE_BASE="fixture/protected"']
            event = folder / "events.o"
            sp.run(cc + ["-std=c11", *flags, "-c", str(UNIT / "communication/cabinet_view_mqtt.c"),
                         "-o", str(event)], check=True)
            files = sorted((COMM / "src").glob("*.cpp")) + sorted((GMR / "src").glob("*.cpp"))
            # Count full signal reads in the real core. Other GMR users keep their original binding.
            core = COMM / "src/communication_core.cpp"
            files.remove(core)
            obj = folder / "observed_core.o"
            sp.run(cxx + ["-std=c++17", "-pthread", "-fno-exceptions", "-fno-rtti", *flags,
                          "-Dgmr_read_batch=observed_signal_read", "-c", str(core), "-o", str(obj)], check=True)
            files.append(obj)
            if commissioned:
                valve = folder / "valve.o"
                sp.run(cc + ["-std=c11", *flags, "-c", str(COMM / "src/gateway_relay.c"),
                             "-o", str(valve)], check=True)
                files.append(valve)
            exe = folder / ("test.exe" if os.name == "nt" else "test")
            sp.run(cxx + ["-std=c++17", "-pthread", "-fno-exceptions", "-fno-rtti", *flags,
                          *map(str, files), str(event), "-lm", "-o", str(exe)], check=True)
            result = sp.run([str(exe)], text=True, capture_output=True)
            print(result.stdout.strip())
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("WIFI_REJOIN_PASS", result.stdout)
            self.assertIn("CABINET_MQTT_PASS", result.stdout)
            if commissioned:
                self.assertIn("CABINET_EVENTS_PASS", result.stdout)
            tick = driver.split("void comm_mqtt_driver_tick(void)\n{", 1)[1].split("\n}", 1)[0]
            self.assertLess(tick.index("cabinet_view_tick();"), tick.index("!link_due()"))


if __name__ == "__main__":
    unittest.main()
