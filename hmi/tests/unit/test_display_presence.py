"""Exercise the actual MQTT decoder, presence register, timers and touch gate."""
from pathlib import Path
import os, shlex, subprocess, tempfile, unittest
import yaml


class DisplayPresence(unittest.TestCase):
    def test_presence(self):
        components = Path(__file__).resolve().parents[2] / "firmware/components"
        comm = components / "communication"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "presence.exe"
            subprocess.run(shlex.split(os.environ.get("CXX", "c++")) + [
                "-std=c++17", "-Wall", "-Wextra", "-Werror", "-UNDEBUG",
                "-DHMI_PRESENCE_LIVE=1", '-DHMI_DISPLAY_AREA="test_zone"', "-I", str(comm/"src"), "-I", str(comm/"include"),
                "-I", str(components/"gmr/include"), "-I", str(components/"graphics/private"),
                "-I", str(components/"platform_services/system_manager"),
                str(Path(__file__).parent/"communication/presence.cpp"),
                str(comm/"src/communication_energy_update.cpp"),
                str(components/"gmr/src/gmr_presence.cpp"), "-o", str(exe)], check=True)
            class Loader(yaml.SafeLoader):
                pass
            Loader.add_constructor("!input", lambda loader, node: loader.construct_scalar(node))
            path = components.parents[2] / "ha/blueprints/hmi_display_presence.yaml"
            config = yaml.load(path.read_text(encoding="utf-8"), Loader=Loader)
            self.assertEqual(config["trigger"][1]["seconds"], "/15")
            self.assertIsNone(config["trigger"][0]["to"])
            self.assertEqual(config["trigger"][0]["entity_id"], "room_sensors")
            payloads = []
            branches = config["action"][0]
            actions = []
            for state, choice in zip(("on", "off"), branches["choose"]):
                self.assertIn(f"reading == '{state}'", choice["conditions"])
                actions.append(choice["sequence"][0])
            actions.append(branches["default"][0])
            for action in actions:
                self.assertEqual(action["service"], "mqtt.publish")
                data = action["data"]
                self.assertEqual(data["topic"], "hmi/display/presence/{{ room }}")
                self.assertIs(data["retain"], False)
                self.assertEqual(data["qos"], 0)
                payloads.append(data["payload"])
            subprocess.run([str(exe), *payloads], check=True)
