"""The firmware consumer of smarthome.energy.update/1 (#104) runs the shared fixtures.

Every fixture in shared/fixtures/energy/update_v1 is fed byte for byte to the C++
parser in the communication component; its result must equal the fixture's
``expect`` exactly, as the Python reference consumer's does.
"""
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools"))

import energy_update as eu  # noqa: E402

FIXTURES = ROOT / "shared/fixtures/energy/update_v1"
COMPONENT = ROOT / "hmi/firmware/components/communication"
RUNNER = Path(__file__).resolve().parent / "communication/energy_update_runner.cpp"


def payload_bytes(fx):
    if "payload_hex" in fx:
        return bytes.fromhex(fx["payload_hex"])
    return None if fx["payload"] is None else fx["payload"].encode("utf-8")


class EnergyUpdateFirmwareConsumer(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.exe = tmp / ("runner.exe" if os.name == "nt" else "runner")
        cxx = shlex.split(os.environ.get("CXX", "c++"))
        subprocess.run(cxx + ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-pedantic", "-fno-exceptions",
                              "-fno-rtti", "-I", str(COMPONENT / "include"), str(RUNNER),
                              str(COMPONENT / "src/communication_energy_update.cpp"), "-o", str(cls.exe)],
                       check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_payload(self, payload, age_ms=0, timeout_ms=30000):
        """The C++ result, checked against the Python reference for the same input."""
        got = self._run(payload, age_ms, timeout_ms)
        self.assertEqual(got, eu.evaluate(payload, age_ms, timeout_ms))
        return got

    def _run(self, payload, age_ms, timeout_ms):
        path = "--none"
        if payload is not None:
            path = Path(self.tmp.name) / "payload.bin"
            path.write_bytes(payload)
        out = subprocess.run([str(self.exe), str(path), str(age_ms), str(timeout_ms)],
                             check=True, capture_output=True, text=True).stdout
        return json.loads(out)

    def test_every_fixture(self):
        fixtures = sorted(FIXTURES.glob("*.json"))
        self.assertGreaterEqual(len(fixtures), 40)
        for p in fixtures:
            fx = json.loads(p.read_text(encoding="utf-8"))
            with self.subTest(fixture=p.stem):
                got = self._run(payload_bytes(fx), fx["age_ms"], fx["timeout_ms"])
                self.assertEqual(got, fx["expect"])

    def test_inputs_the_fixtures_do_not_spell_out(self):
        def rejected(raw):
            return self.run_payload(raw)["message"] == "rejected"
        # Grammar edges: leading zeros, bare signs and points, literals, escapes, control characters.
        for raw in (b'{"v":01}', b'{"v":1,"pv_w":-}', b'{"v":1,"pv_w":1.}', b'{"v":1,"pv_w":.5}',
                    b'{"v":1,"pv_w":+1}', b'{"v":1,"pv_w":tru}', b'{"v":1,"pv_w":Infinity}',
                    b'{"v":1,"consumers":[{"name":"a\\x","w":1}]}', b'{"v":1,"consumers":[{"name":"a\nb","w":1}]}',
                    b'{"v":1,"consumers":[{"name":"\\u12","w":1}]}', b'', b'   ', b'{', b'{"v":1,}',
                    b'{"v":1 "pv_w":1}', b'{"v":1,"pv_w":[1,]}', b'\xef\xbb\xbf{"v":1}',
                    b'{"v":1,"consumers":[{"name":"\xc0\xaf","w":1}]}', b'{"v":1,"pv_w":"\xed\xa0\x80"}',
                    b'{"v":1,"pv_w":"\xf4\x90\x80\x80"}', b'{"v":1,"pv_w":"\xe2\x82"}'):
            with self.subTest(raw=raw):
                self.assertTrue(rejected(raw))
        # Accepted: escapes decode, a lone surrogate is just a non-ASCII name, deep but allowed nesting.
        out = self.run_payload(b'{"\\u0076":1,"consumers":[{"name":"\\ud800","w":1}],"pv_w":{"a":{"a":2}}}')
        self.assertEqual((out["message"], out["consumers"], out["fields"]["pv_w"]),
                         ("accepted", {"state": "invalid"}, {"state": "invalid"}))
        out = self.run_payload(b'{"v":1,"consumers":[{"name":"\\ud83d\\ude00","w":1},{"name":"\\/\\"","w":2}]}')
        self.assertEqual(out["consumers"], {"state": "invalid"})
        out = self.run_payload(b'{"v":1,"consumers":[{"name":"\\/\\"\\\\","w":2}]}')
        self.assertEqual(out["consumers"]["items"], [{"name": '/"\\', "state": "valid", "value": 2}])
        # Big numbers never overflow into the range.
        out = self.run_payload(b'{"v":1,"pv_w":184467440737095516160,"grid_w":-99999999999999999999999}')
        self.assertEqual((out["fields"]["pv_w"], out["fields"]["grid_w"]), ({"state": "invalid"}, {"state": "invalid"}))
        # A unique key repeated in two different consumers is fine; two separate objects.
        out = self.run_payload(b'{"v":1,"consumers":[{"name":"A","w":1},{"w":2,"name":"B"}]}')
        self.assertEqual([i["name"] for i in out["consumers"]["items"]], ["A", "B"])

    def test_random_mutations_agree_with_the_reference(self):
        """Seeded mutations of the fixture payloads: C++ and Python must agree on every one."""
        import random
        seeds = []
        for p in sorted(FIXTURES.glob("*.json")):
            payload = payload_bytes(json.loads(p.read_text(encoding="utf-8")))
            if payload:
                seeds.append(payload)
        alphabet = b'{}[]",:\\u0123456789.-+eE tfnrlsa\x00\x1f\x7f\xc3\xa9\xed\xa0\x80\xff'
        chunks = [b"1", b".5", b"e3", b"null", b'"x"', b"[", b"]", b"{", b"}", b",", b"\\ud800", b"\\u0076", b"-0"]
        rnd = random.Random(104)
        for _ in range(150):
            b = bytearray(rnd.choice(seeds))
            for _ in range(rnd.randint(1, 4)):
                op, pos = rnd.randint(0, 3), rnd.randint(0, len(b))
                if op == 0 and b:
                    b[min(pos, len(b) - 1)] = rnd.choice(alphabet)
                elif op == 1:
                    b[pos:pos] = bytes([rnd.choice(alphabet)])
                elif op == 2 and b:
                    del b[min(pos, len(b) - 1)]
                else:
                    b[pos:pos] = rnd.choice(chunks)
            with self.subTest(payload=bytes(b)):
                self.run_payload(bytes(b))


if __name__ == "__main__":
    unittest.main()
