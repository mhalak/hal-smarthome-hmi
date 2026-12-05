"""Behaviour tests for the read-only energy snapshot contract (v1).

The checked-in fixtures in shared/fixtures/energy/v1 are the shared truth:
a producer must emit each ``snapshot`` and a consumer, given ``now`` and
``config``, must reach each ``expect``. This file runs the Python reference
consumer against them.
"""
import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools"))

import energy_contract as ec  # noqa: E402

FIXTURE_DIR = ROOT / "shared" / "fixtures" / "energy" / "v1"
FIXTURES = {p.stem: json.loads(p.read_text(encoding="utf-8")) for p in sorted(FIXTURE_DIR.glob("*.json"))}

NOW = "2026-12-04T12:00:00Z"
CFG = {"stale_after_s": 30, "max_skew_s": 5, "battery": "absent"}


def snap(**m):
    return {"contract": ec.CONTRACT, "sent_at": NOW, "measurements": m}


def meas(value, unit="W", sampled="2026-12-04T11:59:58Z", quality="good"):
    return {"value": value, "unit": unit, "sampled_at": sampled, "quality": quality}


class FixtureConformance(unittest.TestCase):
    def test_fixtures_exist(self):
        self.assertGreaterEqual(len(FIXTURES), 15)

    def test_every_fixture_matches_reference_consumer(self):
        for name, fx in FIXTURES.items():
            with self.subTest(fixture=name):
                self.assertEqual(ec.evaluate(fx["snapshot"], fx["now"], fx["config"]), fx["expect"])

    def test_fixture_shape(self):
        for name, fx in FIXTURES.items():
            with self.subTest(fixture=name):
                self.assertEqual(set(fx), {"contract", "name", "description", "now", "config", "snapshot", "expect"})
                self.assertEqual(fx["contract"], ec.CONTRACT)
                self.assertEqual(fx["name"], name)
                self.assertEqual(set(fx["config"]), {"stale_after_s", "max_skew_s", "battery"})

    def test_required_scenarios_are_covered(self):
        grid = {f["expect"]["flow"]["grid"] for f in FIXTURES.values()}
        self.assertTrue({"import", "export", "zero", "unknown"} <= grid)
        states = {s["state"] for f in FIXTURES.values() for k, s in f["expect"].items() if k != "flow"}
        self.assertTrue({"valid", "missing", "stale", "invalid"} <= states)
        zero = [f for f in FIXTURES.values()
                if all(f["expect"][k]["state"] == "valid" and f["expect"][k]["value_w"] == 0 for k in ("pv", "grid", "house"))]
        self.assertTrue(zero, "a true-zero fixture is required")
        sources = {f["expect"]["house"]["source"] for f in FIXTURES.values()}
        self.assertTrue({"measured", "derived", "none"} <= sources)

    def test_fixtures_are_schema_valid_or_rejected_whole(self):
        # A fixture either has a well-formed envelope, or the consumer rejects
        # the whole snapshot: every reading invalid, grid flow unknown.
        for name, fx in FIXTURES.items():
            if fx["snapshot"] is None:
                continue
            with self.subTest(fixture=name):
                if ec.snapshot_errors(fx["snapshot"]):
                    self.assertEqual({fx["expect"][k]["state"] for k in ("pv", "grid", "house")}, {"invalid"})
                    self.assertEqual(fx["expect"]["flow"]["grid"], "unknown")
                else:
                    self.assertEqual(ec.schema_errors(fx["snapshot"]), [], "per-measurement schema errors")

    def test_malformed_envelope_and_naive_timestamp_are_covered(self):
        rejected = [n for n, f in FIXTURES.items() if f["snapshot"] is not None and ec.snapshot_errors(f["snapshot"])]
        self.assertGreaterEqual(len(rejected), 3, "contract version, missing sent_at, unknown measurement")
        self.assertIn("20_invalid_naive_timestamp", FIXTURES)


class Semantics(unittest.TestCase):
    def test_zero_is_valid_not_missing(self):
        r = ec.evaluate(snap(pv_power=meas(0), grid_power=meas(0), house_power=meas(0)), NOW, CFG)
        self.assertEqual(r["grid"], {"state": "valid", "value_w": 0})
        self.assertEqual(r["flow"]["grid"], "zero")

    def test_sign_convention(self):
        imp = ec.evaluate(snap(grid_power=meas(250)), NOW, CFG)
        exp = ec.evaluate(snap(grid_power=meas(-250)), NOW, CFG)
        self.assertEqual((imp["flow"]["grid"], imp["grid"]["value_w"]), ("import", 250))
        self.assertEqual((exp["flow"]["grid"], exp["grid"]["value_w"]), ("export", -250))

    def test_stale_boundary_is_inclusive_of_limit(self):
        at_limit = ec.evaluate(snap(grid_power=meas(1, sampled="2026-12-04T11:59:30Z")), NOW, CFG)
        over = ec.evaluate(snap(grid_power=meas(1, sampled="2026-12-04T11:59:29Z")), NOW, CFG)
        self.assertEqual(at_limit["grid"]["state"], "valid")
        self.assertEqual(over["grid"], {"state": "stale", "value_w": None})

    def test_boolean_and_string_values_are_invalid(self):
        for bad in (True, "100", [1]):
            with self.subTest(value=bad):
                r = ec.evaluate(snap(grid_power=meas(bad)), NOW, CFG)
                self.assertEqual(r["grid"], {"state": "invalid", "value_w": None})

    def test_out_of_range_is_invalid(self):
        r = ec.evaluate(snap(grid_power=meas(2_000_000)), NOW, CFG)
        self.assertEqual(r["grid"]["state"], "invalid")

    def test_unparseable_timestamp_is_invalid(self):
        r = ec.evaluate(snap(grid_power=meas(5, sampled="yesterday")), NOW, CFG)
        self.assertEqual(r["grid"]["state"], "invalid")

    def test_derived_house_is_never_clamped(self):
        r = ec.evaluate(snap(pv_power=meas(100), grid_power=meas(-400)), NOW, CFG)
        self.assertEqual(r["house"], {"state": "invalid", "value_w": None, "source": "none"})

    def test_measured_house_is_preferred_over_derivation(self):
        r = ec.evaluate(snap(pv_power=meas(5000), grid_power=meas(-1000), house_power=meas(3500)), NOW, CFG)
        self.assertEqual(r["house"], {"state": "valid", "value_w": 3500, "source": "measured"})

    def test_stale_measured_house_is_not_masked_by_derivation(self):
        r = ec.evaluate(snap(pv_power=meas(5000), grid_power=meas(-1000),
                             house_power=meas(4000, sampled="2026-12-04T11:58:00Z")), NOW, CFG)
        self.assertEqual(r["house"]["state"], "stale")
        self.assertEqual(r["house"]["source"], "none")

    def test_unknown_battery_blocks_derivation(self):
        cfg = dict(CFG, battery="present")
        r = ec.evaluate(snap(pv_power=meas(5000), grid_power=meas(-1000)), NOW, cfg)
        self.assertEqual(r["house"]["state"], "missing")

    def test_no_snapshot_means_all_missing(self):
        r = ec.evaluate(None, NOW, CFG)
        self.assertEqual({r[k]["state"] for k in ("pv", "grid", "house")}, {"missing"})
        self.assertEqual(r["flow"]["grid"], "unknown")

    def assert_rejected(self, snapshot):
        r = ec.evaluate(snapshot, NOW, CFG)
        for k in ("pv", "grid", "house"):
            self.assertEqual(r[k]["state"], "invalid", k)
            self.assertIsNone(r[k]["value_w"], k)
        self.assertEqual(r["house"]["source"], "none")
        self.assertEqual(r["flow"]["grid"], "unknown")

    def test_missing_sent_at_rejects_whole_snapshot(self):
        s = snap(grid_power=meas(250))
        del s["sent_at"]
        self.assert_rejected(s)

    def test_naive_sent_at_rejects_whole_snapshot(self):
        s = snap(grid_power=meas(250))
        s["sent_at"] = "2026-12-04T12:00:00"
        self.assert_rejected(s)

    def test_unknown_measurement_rejects_whole_snapshot(self):
        self.assert_rejected(snap(grid_power=meas(250), battery_power=meas(10)))

    def test_unknown_top_level_field_rejects_whole_snapshot(self):
        s = snap(grid_power=meas(250))
        s["extra"] = 1
        self.assert_rejected(s)

    def test_non_object_measurements_reject_whole_snapshot(self):
        self.assert_rejected({"contract": ec.CONTRACT, "sent_at": NOW, "measurements": []})
        self.assert_rejected(snap(grid_power=250))

    def test_naive_sampled_at_is_invalid_reading_only(self):
        r = ec.evaluate(snap(pv_power=meas(100), grid_power=meas(5, sampled="2026-12-04T11:59:58")), NOW, CFG)
        self.assertEqual(r["grid"], {"state": "invalid", "value_w": None})
        self.assertEqual(r["pv"], {"state": "valid", "value_w": 100})

    def test_default_config_matches_decided_values(self):
        self.assertEqual(ec.DEFAULT_CONFIG, {"stale_after_s": 30, "max_skew_s": 5, "battery": "absent"})

    def test_schema_errors_report_problems(self):
        self.assertTrue(ec.schema_errors({"contract": ec.CONTRACT}))
        self.assertTrue(ec.schema_errors(snap(grid_power={"value": 1})))


if __name__ == "__main__":
    unittest.main()
