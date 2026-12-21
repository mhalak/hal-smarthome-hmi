"""Compile the shared gateway relay state machine with an isolated fake publisher."""
import json
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

COMM=Path(__file__).resolve().parents[2]/"firmware/components/communication"

class Gateway(unittest.TestCase):
    def test_explicit_relay(self):
        with tempfile.TemporaryDirectory() as d:
            exe=Path(d)/"gateway.exe"
            subprocess.run(shlex.split(os.environ.get("CC","cc"))+[
                "-std=c11","-Wall","-Wextra","-Werror","-I",str(COMM.parent/"gmr/include"),"-I",str(COMM/"src"),"-I",str(COMM/"include"),
                str(Path(__file__).with_name("communication")/"gateway.c"),
                str(COMM/"src/gateway_relay.c"),"-o",str(exe)],check=True)
            lines = subprocess.check_output([exe], text=True).splitlines()
            fixture = json.loads((COMM.parents[3]/"shared/fixtures/water-open-v1.json").read_text())
            self.assertEqual(lines[:2], [fixture["request_topic"], fixture["result_topic"]])
            self.assertEqual([json.loads(line) for line in lines[2:]], fixture["frames"])
            self.assertEqual([f["phase"] for f in fixture["frames"]], ["press"] + ["hold"] * 19 + ["complete", "release"])
            for outcome in ("confirmed", "failed"):
                self.assertEqual(fixture[outcome], fixture["frames"][0]["id"] + ":" + outcome)
