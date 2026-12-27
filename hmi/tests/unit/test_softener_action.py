"""Exercise both ends of a synthetic request without a broker or appliance."""
import asyncio
import importlib.util
import json
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest
from unittest.mock import AsyncMock

ROOT = Path(__file__).resolve().parents[3]
COMM = ROOT / "hmi/firmware/components/communication"
FIX = json.loads((ROOT / "shared/fixtures/softener-action-v1.json").read_text())
REQUEST = json.dumps(FIX["request"], separators=(",", ":"))
NOW = FIX["request"]["ts_ms"]


class SoftenerAction(unittest.IsolatedAsyncioTestCase):
    def test_panel(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "action.exe"
            subprocess.run(shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c11", "-Wall", "-Wextra", "-Werror",
                "-I", str(COMM.parent / "gmr/include"), "-I", str(COMM / "include"),
                "-I", str(COMM / "src"), str(COMM / "src/ha_action.c"),
                str(Path(__file__).with_name("communication") / "test_ha_action.c"),
                "-o", str(exe)], check=True)
            lines = subprocess.check_output([exe, FIX["panel"], FIX["result"]], text=True).splitlines()
            self.assertEqual(lines, [FIX["request_topic"], FIX["result_topic"], REQUEST])

    async def test_receiver(self):
        path = ROOT / "ha/custom_components/hmi_actions/protocol.py"
        spec = importlib.util.spec_from_file_location("receiver", path)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        start = AsyncMock(return_value="requested")
        receiver = mod.Receiver(FIX["panel"], start)
        self.assertEqual((receiver.request_topic, receiver.result_topic),
                         (FIX["request_topic"], FIX["result_topic"]))
        for msg in ("", "{}", REQUEST + " ", REQUEST.replace('"v":1', '"v":1,"v":1'),
                    REQUEST.replace('"v":1', '"v":2'), REQUEST.replace("softener", "valve"),
                    REQUEST.replace("0123", "+123"), REQUEST.replace("}", ',"device_id":"other"}')):
            self.assertIsNone(await receiver.receive(msg, False, NOW))
        for retained, now in [(True, NOW), (False, NOW + 5000), (False, NOW - 5000)]:
            self.assertIsNone(await receiver.receive(REQUEST, retained, now))
        start.assert_not_awaited()
        task = asyncio.create_task(receiver.receive(REQUEST, False, NOW))
        await asyncio.sleep(0)
        self.assertIsNone(await receiver.receive(REQUEST, False, NOW))
        self.assertEqual(await task, FIX["result"])
        start.assert_awaited_once_with(FIX["request"]["id"])
        other = REQUEST.replace("0123", "abcd")
        self.assertTrue((await receiver.receive(other, False, NOW)).endswith(":rejected"))
        start.assert_awaited_once()
        start.return_value = "unknown"
        self.assertTrue((await mod.Receiver("panel", start).receive(REQUEST, False, NOW)).endswith(":unknown"))
