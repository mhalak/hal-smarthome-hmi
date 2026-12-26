"""Exercise the same per-task receive deadlines as the ESP-MQTT driver."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

COMM = Path(__file__).resolve().parents[2] / "firmware/components/communication"


class MqttReceive(unittest.TestCase):
    def test_receive_deadlines(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "receive.exe"
            subprocess.run(shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(COMM / "esp"),
                str(Path(__file__).with_name("communication") / "mqtt_receive.c"),
                "-o", str(exe)], check=True)
            subprocess.run([exe], check=True)
