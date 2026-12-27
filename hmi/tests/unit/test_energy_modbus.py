"""Offline producer for the existing Energy bank. No serial or network I/O."""
import json
from pathlib import Path
import subprocess
import tempfile
import sys
import unittest

ROOT=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(ROOT/"tools"))
import energy_modbus as bank


class EnergyBank(unittest.TestCase):
    def test_signed_and_scaled_words(self):
        path=ROOT/"shared/fixtures/energy/update_v1/01_full_message.json"
        payload=json.loads(path.read_text(encoding="utf-8"))["payload"].encode()
        result=bank.encode(payload,sequence=65535,heartbeat=0,age_ms=30000,timeout_ms=30000)
        words=result["words"]
        self.assertEqual(len(words),30)
        self.assertEqual(words[:10],[65535,0,32767,0,3200,65535,64336,0,2000,124])
        self.assertEqual(words[22]*65536+words[23],12345678)
        self.assertEqual(words[26:],[65535,64036,725,65535])
        self.assertEqual(result["unmapped"],["consumers"])
        self.assertEqual(result["invalid"],[])

    def test_partial(self):
        result=bank.encode(b'{"v":1,"pv_w":null,"grid_w":0,"house_w":-5,"battery_pct":0.1}',
                           sequence=1,heartbeat=65535,age_ms=0,timeout_ms=30000)
        self.assertEqual(result["words"],[1,65535,0x4002]+[0]*25+[1,1])
        self.assertEqual(result["invalid"],["house_w"])
        self.assertEqual(result["unmapped"],[])

    def test_file_preview(self):
        with tempfile.TemporaryDirectory() as root:
            sample=Path(root)/"energy.json"
            cmd=[sys.executable,str(ROOT/"tools/energy_modbus.py"),str(sample),
                 "--age-ms","100","--timeout-ms","30000","--sequence","31","--heartbeat","14"]
            sample.write_bytes(b'{"v":1,"grid_w":-1}')
            result=subprocess.run(cmd,capture_output=True,check=True)
            self.assertEqual(json.loads(result.stdout)["words"][:7],[31,14,2,0,0,65535,65535])
            sample.write_bytes(b'not a message')
            result=subprocess.run(cmd,capture_output=True)
            self.assertNotEqual(result.returncode,0)
            self.assertEqual(result.stdout,b"")

    def test_reject(self):
        args=dict(payload=b'{"v":1,"grid_w":0}',sequence=1,heartbeat=1,age_ms=0,timeout_ms=30000)
        for override in [dict(payload=None),dict(payload=b'{}'),dict(age_ms=30001),
                         dict(sequence=0),dict(sequence=65536),dict(sequence=True),
                         dict(heartbeat=False),dict(heartbeat=65536),dict(heartbeat=-1),
                         dict(sequence=1.5),dict(age_ms=True),dict(timeout_ms=0)]:
            with self.subTest(override=override),self.assertRaises(ValueError):
                bank.encode(**{**args,**override})
