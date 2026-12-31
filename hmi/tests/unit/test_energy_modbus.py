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
    def test_v2_quality_and_consumers(self):
        opts = dict(sequence=65535, heartbeat=0, age_ms=0, timeout_ms=30000, version=2)
        payload = (b'{"v":1,"grid_w":-430,"house_w":-2,"pv_w":null,"consumers":['
                   b'{"name":"AB","w":0},{"name":"C","w":1000000},'
                   b'{"name":"D","w":null},{"name":"E","w":-1}]}')
        result = bank.encode(payload, **opts)
        w = result["words"]
        self.assertEqual(len(w), 122)
        self.assertEqual(w[:7], [65535, 0, 2, 0, 0, 65535, 65106])
        self.assertEqual(w[29:33], [4, 0xE204, 0x0FFF, 0])
        self.assertEqual(w[33:44], [0x4142] + [0]*10)
        self.assertEqual([w[54], w[65], w[76]], [0x4240, 0xFFFF, 0xFFFE])
        self.assertEqual(w[77:], [0]*44 + [65535])
        self.assertEqual(result["unmapped"], [])
        self.assertEqual(result["invalid"], ["house_w"])
        for value, code in [('null', 0xE2FE), ('[]', 0xE200), ('false', 0xE2FF)]:
            data = ('{"v":1,"grid_w":0,"consumers":' + value + '}').encode()
            self.assertEqual(bank.encode(data, **opts)["words"][30], code)
        for version in (0, 3, True, 2.0):
            with self.assertRaises(ValueError):
                bank.encode(payload, **dict(opts, version=version))

    def test_v2_maximum_list(self):
        rows = [{"name":str(k)*20,"w":k*100000} for k in range(1,9)]
        data = json.dumps({"v":1,"consumers":rows}).encode()
        w = bank.encode(data, sequence=1, heartbeat=7, age_ms=0, timeout_ms=30000, version=2)["words"]
        self.assertEqual(w[30], 0xE208)
        self.assertEqual(w[110:120], [0x3838]*10)
        self.assertEqual(((w[32]&15)<<16) | w[120], 800000)

    def test_v2_ledger(self):
        config = ROOT / "shared/config"
        ledger = json.loads((config / "hmi_modbus_register_map.v1.json").read_text(encoding="utf-8"))
        energy = next(b for b in ledger["blocks"] if b["id"] == "energy")
        spec = json.loads((ROOT / energy["alternate_layout"]).read_text(encoding="utf-8"))
        self.assertEqual(spec["contract"], "smarthome.energy.rtu/2")
        self.assertEqual(spec["first"], energy["first"])
        self.assertLessEqual(spec["first"] + spec["words"] - 1, energy["last"])
        self.assertLessEqual(9 + 2 * spec["words"], 256)
        self.assertEqual(ROOT / spec["scalar_layout"], bank.MAPPING)
        offsets, slots = spec["offsets"], spec["list"]
        self.assertEqual(offsets["slots"] + slots["capacity"] * slots["slot_words"],
                         offsets["sequence_commit"])
        args = dict(sequence=723, heartbeat=17, age_ms=0, timeout_ms=30000, version=2)
        data = b'{"v":1,"grid_w":0,"house_w":-2,"consumers":[{"name":"AB","w":null},{"name":"Z","w":-1}]}'
        w = bank.encode(data, **args)["words"]
        self.assertEqual(len(w), spec["words"])
        self.assertEqual([w[offsets[k]] for k in ("sequence_begin", "heartbeat", "validity_bitmask",
                                                  "invalid_bitmask", "sequence_commit")], [723, 17, 2, 4, 723])
        self.assertEqual(w[offsets["list_status"]], int(slots["tag"], 16) + 2)
        self.assertEqual(w[offsets["slots"]], 0x4142)
        for k, key in enumerate(("watts_missing", "watts_invalid")):
            high = (w[offsets["power_high_nibbles"]] >> (12 - 4*k)) & 15
            low = w[offsets["slots"] + (k+1)*slots["slot_words"] - 1]
            self.assertEqual((high << 16) | low, int(slots[key], 16))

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
            extended=subprocess.run(cmd+["--version","2"],capture_output=True,check=True)
            self.assertEqual(len(json.loads(extended.stdout)["words"]),122)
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
