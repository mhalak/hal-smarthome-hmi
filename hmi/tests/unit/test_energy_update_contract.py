"""Behaviour tests for the live MQTT energy update contract (smarthome.energy.update/1).

The checked-in fixtures in shared/fixtures/energy/update_v1 are the shared
truth: a producer must publish messages a consumer accepts, and a consumer,
given each fixture's payload bytes, age and timeout, must reach its
``expect``. This file runs the Python reference consumer against them and
checks that the schema and the reference agree on the fields.
"""
import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools"))

import energy_update as eu  # noqa: E402

FIXTURE_DIR = ROOT / "shared" / "fixtures" / "energy" / "update_v1"
FIXTURES = {p.stem: json.loads(p.read_text(encoding="utf-8")) for p in sorted(FIXTURE_DIR.glob("*.json"))}
SCHEMA = json.loads((ROOT / "shared" / "schemas" / "energy_update.v1.schema.json").read_text(encoding="utf-8"))


def payload_bytes(fx):
    if "payload_hex" in fx:
        return bytes.fromhex(fx["payload_hex"])
    return None if fx["payload"] is None else fx["payload"].encode("utf-8")


def evaluate(text, age_ms=0, timeout_ms=30000):
    return eu.evaluate(None if text is None else text.encode("utf-8"), age_ms, timeout_ms)


class FixtureConformance(unittest.TestCase):
    def test_fixtures_exist_and_are_well_formed(self):
        self.assertGreaterEqual(len(FIXTURES), 30)
        for name, fx in FIXTURES.items():
            with self.subTest(fixture=name):
                self.assertEqual(fx["contract"], eu.CONTRACT)
                self.assertEqual(fx["name"], name)
                self.assertEqual(set(fx["expect"]["fields"]), set(eu.FIELDS))
                self.assertIn(fx["expect"]["message"], ("accepted", "rejected", "none"))

    def test_every_fixture_matches_reference_consumer(self):
        for name, fx in FIXTURES.items():
            with self.subTest(fixture=name):
                got = eu.evaluate(payload_bytes(fx), fx["age_ms"], fx["timeout_ms"])
                self.assertEqual(got, fx["expect"])

    def test_fixtures_cover_every_field_valid_zero_and_invalid(self):
        seen = {k: set() for k in eu.FIELDS}
        for fx in FIXTURES.values():
            for key, value in fx["expect"]["fields"].items():
                seen[key].add(value["state"])
                if value.get("value") == 0:
                    seen[key].add("zero")
        for key, states in seen.items():
            with self.subTest(field=key):
                self.assertLessEqual({"valid", "zero", "missing", "stale", "invalid"}, states)


class Rules(unittest.TestCase):
    def test_zero_is_not_missing(self):
        out = evaluate('{"v":1,"grid_w":0}')
        self.assertEqual(out["fields"]["grid_w"], {"state": "valid", "value": 0})
        self.assertEqual(out["fields"]["pv_w"], {"state": "missing"})

    def test_values_keep_their_decimal_meaning(self):
        out = evaluate('{"v":1,"l1_a":12.4,"vt_kwh":12345.678,"battery_pct":72.5}')["fields"]
        self.assertEqual(out["l1_a"]["value"], 12.4)
        self.assertEqual(out["vt_kwh"]["value"], 12345.678)
        self.assertEqual(out["battery_pct"]["value"], 72.5)

    def test_rejection_does_not_keep_earlier_values(self):
        self.assertEqual(evaluate('{"v":1,"pv_w":}')["fields"]["pv_w"], {"state": "invalid"})

    def test_bad_arguments(self):
        with self.assertRaises(ValueError):
            eu.evaluate(b'{"v":1}', -1, 30000)
        with self.assertRaises(ValueError):
            eu.evaluate(b'{"v":1}', 0, 999)
        with self.assertRaises(ValueError):
            eu.evaluate(b'{"v":1}', 0, 600001)
        with self.assertRaises(TypeError):
            eu.evaluate('{"v":1}', 0, 30000)

    def test_message_errors_name_the_problem_without_values(self):
        self.assertEqual(eu.message_errors(b'{"v":1,"pv_w":12}'), [])
        errs = eu.message_errors(b'{"v":1,"secret_key":"hunter2"}')
        self.assertTrue(errs and all("hunter2" not in e for e in errs))
        self.assertTrue(eu.message_errors(b'{"v":2}'))


class SchemaAgreement(unittest.TestCase):
    def test_schema_lists_exactly_the_reference_fields(self):
        props = SCHEMA["properties"]
        self.assertEqual(SCHEMA["$id"], eu.CONTRACT)
        self.assertFalse(SCHEMA["additionalProperties"])
        self.assertEqual(SCHEMA["required"], ["v"])
        self.assertEqual(set(props), {"v", "consumers", *eu.FIELDS})

    def test_schema_ranges_and_decimals_match_the_reference(self):
        props = SCHEMA["properties"]
        for key, (low, high, decimals) in eu.FIELDS.items():
            with self.subTest(field=key):
                self.assertEqual(props[key]["minimum"], low)
                self.assertEqual(props[key]["maximum"], high)
                self.assertEqual(props[key]["x-decimals"], decimals)
                self.assertEqual(props[key]["type"], ["integer", "null"] if decimals == 0 else ["number", "null"])
        consumers = props["consumers"]
        self.assertEqual(consumers["maxItems"], eu.MAX_CONSUMERS)
        item = consumers["items"]
        self.assertEqual(item["properties"]["name"]["maxLength"], eu.MAX_NAME)
        self.assertEqual(set(item["required"]), {"name", "w"})


if __name__ == "__main__":
    unittest.main()
