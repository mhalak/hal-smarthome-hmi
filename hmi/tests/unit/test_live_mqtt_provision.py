import csv
import io
import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools"))
from live_mqtt_provision import config_rows, write_csv


class LiveProvisionTests(unittest.TestCase):
    GOOD = dict(wifi_ssid="Example WiFi", wifi_pass="example-password",
                mqtt_uri="mqtts://broker.example:8883", mqtt_user="read-only",
                mqtt_pass="example,secret", t_hb="example/hb", t0="example/pv",
                t1="example/grid", t2="example/house")

    def test_dedicated_telemetry_namespace(self):
        rows = config_rows(self.GOOD)
        out = io.StringIO()
        write_csv(out, rows)
        parsed = list(csv.DictReader(io.StringIO(out.getvalue())))
        self.assertEqual(parsed[0], dict(key="comm", type="namespace", encoding="", value=""))
        self.assertEqual({r["key"]: r["value"] for r in parsed[1:]},
                         {**self.GOOD, "transport": "mqtt", "hb_ms": "30000"})

    def test_bad_inputs(self):
        for patch in (dict(mqtt_prefix="example/control"), dict(transport="modbus_rtu"),
                      dict(t1="example/+"), dict(t1="example/pv"), dict(t0=""),
                      dict(mqtt_uri="mqtt://user:password@host"), dict(mqtt_uri="mqtts://host:0"),
                      dict(mqtt_pass=""), dict(wifi_pass="short"), dict(hb_ms=999),
                      dict(mqtt_cid="invalid/id"), dict(mqtt_pass="line\nbreak"),
                      dict(wifi_ssid="x"*33)):
            with self.subTest(keys=list(patch)), self.assertRaises(ValueError):
                config_rows({**self.GOOD, **patch})
        for key in self.GOOD:
            with self.subTest(missing=key), self.assertRaises(ValueError):
                config_rows({k:v for k,v in self.GOOD.items() if k != key})

    def test_cli_generation_and_failure(self):
        import json
        import subprocess
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            gen = root / "components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py"
            gen.parent.mkdir(parents=True)
            gen.write_text("import sys,pathlib\nassert sys.argv[1]=='generate'\n"
                           "assert 'comm,namespace' in pathlib.Path(sys.argv[2]).read_text()\n"
                           "pathlib.Path(sys.argv[3]).write_bytes(bytes(int(sys.argv[4],0)))\n")
            src, dest = root / "private.json", root / "private.bin"
            src.write_text(json.dumps(self.GOOD))
            cmd = [sys.executable, str(Path(__file__).resolve().parents[3] /
                                     "tools/live_mqtt_provision.py"), str(src), str(dest),
                   "--idf-path", str(root)]
            result = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(dest.stat().st_size, 0x6000)
            self.assertNotIn(self.GOOD["mqtt_pass"], result.stdout + result.stderr)
            self.assertNotEqual(subprocess.run(cmd, capture_output=True).returncode, 0)
            dest.unlink()
            gen.write_text("raise SystemExit(1)")
            self.assertNotEqual(subprocess.run(cmd, capture_output=True).returncode, 0)
            self.assertFalse(dest.exists())
