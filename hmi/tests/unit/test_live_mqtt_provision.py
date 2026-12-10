import csv
import io
import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools"))
from live_mqtt_provision import config_rows, write_csv, load_config, export_yaml


class LiveProvisionTests(unittest.TestCase):
    GOOD = dict(wifi_ssid="Example WiFi", wifi_pass="example-password",
                mqtt_uri="mqtts://broker.example:8883", mqtt_user="read-only",
                mqtt_pass="example,secret", t_energy="example/energy")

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
                      dict(t_energy="example/+"), dict(t_energy="example/#"), dict(t_energy=""),
                      dict(t_energy="has space"), dict(t1="example/+"), dict(t0=""), dict(t9="example/x"),
                      dict(mqtt_uri="mqtt://user:password@host"), dict(mqtt_uri="mqtts://host:0"),
                      dict(mqtt_pass=""), dict(wifi_pass="short"), dict(hb_ms=999),
                      dict(mqtt_cid="invalid/id"), dict(mqtt_pass="line\nbreak"),
                      dict(wifi_ssid="x"*33)):
            with self.subTest(keys=list(patch)), self.assertRaises(ValueError):
                config_rows({**self.GOOD, **patch})
        for key in ("wifi_ssid", "wifi_pass", "mqtt_uri", "mqtt_user"):
            with self.subTest(missing=key), self.assertRaises(ValueError):
                config_rows({k:v for k,v in self.GOOD.items() if k != key})
        # Older per-signal and heartbeat topics are accepted in an input and dropped (#104).
        old = {**self.GOOD, "t_hb": "example/hb", "t0": "example/pv", "t8": "example/l3_power"}
        self.assertEqual(config_rows(old), config_rows(self.GOOD))

    def test_broker_only_configuration(self):
        basic = {key: self.GOOD[key] for key in ("wifi_ssid", "wifi_pass", "mqtt_uri")}
        self.assertEqual(config_rows(basic), {**basic, "transport": "mqtt", "hb_ms": "30000"})
        self.assertNotIn("mqtt_pass", export_yaml(basic))
        self.assertNotIn("t_energy", config_rows(basic))
        self.assertIn("t_energy", config_rows({**basic, "t_energy": "example/energy"}))

    def test_yaml_roundtrip_and_redaction(self):
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "config.yaml"
            full = export_yaml(self.GOOD, include_secrets=True)
            p.write_text(full)
            self.assertEqual(config_rows(load_config(p)), config_rows(self.GOOD))
            redacted = export_yaml(self.GOOD)
            self.assertNotIn(self.GOOD["wifi_pass"], redacted)
            self.assertNotIn(self.GOOD["mqtt_pass"], redacted)
            p.write_text(redacted)
            with self.assertRaises(ValueError):
                load_config(p)
            for invalid in (full.replace("schema_version: 1", "schema_version: 2"),
                            full + "\nschema_version: 1\n",
                            full.replace("complete: true", "complete: false"),
                            full.replace("wifi_ssid:", "wifi_ssid: &alias") + "\nextra: *alias\n",
                            "!!python/object:example {}"):
                p.write_text(invalid)
                with self.assertRaises(ValueError):
                    load_config(p)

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
            backup = root / "backup.yaml"
            export_cmd = cmd[:3] + [str(backup), "--export-yaml"]
            self.assertEqual(subprocess.run(export_cmd, capture_output=True).returncode, 0)
            self.assertNotIn(self.GOOD["wifi_pass"], backup.read_text())
            self.assertNotIn(self.GOOD["mqtt_pass"], backup.read_text())
            backup.unlink()
            self.assertEqual(subprocess.run(export_cmd + ["--include-secrets"], capture_output=True).returncode, 0)
            self.assertEqual(config_rows(load_config(backup)), config_rows(self.GOOD))
            yaml_dest = root / "yaml.bin"
            self.assertEqual(subprocess.run(cmd[:2] + [str(backup), str(yaml_dest)] + cmd[4:], capture_output=True).returncode, 0)
            self.assertEqual(yaml_dest.stat().st_size, 0x6000)
            self.assertNotEqual(subprocess.run(cmd, capture_output=True).returncode, 0)
            dest.unlink()
            gen.write_text("raise SystemExit(1)")
            self.assertNotEqual(subprocess.run(cmd, capture_output=True).returncode, 0)
            self.assertFalse(dest.exists())
