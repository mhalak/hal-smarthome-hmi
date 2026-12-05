"""Checks for the energy source mapping (placeholders until verified on site).

The mapping must never carry invented values: an ``unknown`` source has every
hardware field null, and a ``verified`` one must be complete.
"""
import copy
import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools"))

import energy_contract as ec  # noqa: E402

MAPPING = json.loads((ROOT / "shared/config/energy_source_mapping.v1.json").read_text(encoding="utf-8"))

VERIFIED_GRID = {
    "status": "verified",
    "path": "modbus",
    "device": "example meter",
    "source_id": "register 0x0000",
    "native_unit": "kW",
    "scale_to_w": 1000,
    "native_sign": "inverted",
    "boundary": "grid connection point, AC",
    "cadence_s": 1,
    "verified_by": "tester",
    "verified_on": "2026-12-04",
}


class CheckedInMapping(unittest.TestCase):
    def test_checked_in_mapping_is_valid(self):
        self.assertEqual(ec.mapping_errors(MAPPING), [])

    def test_all_three_quantities_listed(self):
        self.assertEqual(set(MAPPING["sources"]), {"pv_power", "grid_power", "house_power"})

    def test_defaults_match_reference_consumer(self):
        self.assertEqual(MAPPING["consumer_defaults"], ec.DEFAULT_CONFIG)


class Rules(unittest.TestCase):
    def with_grid(self, src):
        m = copy.deepcopy(MAPPING)
        m["sources"]["grid_power"] = src
        return m

    def test_unknown_source_with_invented_value_is_rejected(self):
        src = dict(MAPPING["sources"]["grid_power"], source_id="sensor.guess")
        self.assertTrue(ec.mapping_errors(self.with_grid(src)))

    def test_complete_verified_source_is_accepted(self):
        self.assertEqual(ec.mapping_errors(self.with_grid(dict(VERIFIED_GRID, needed=None))), [])

    def test_incomplete_verified_source_is_rejected(self):
        src = dict(VERIFIED_GRID, needed=None, native_sign=None)
        self.assertTrue(ec.mapping_errors(self.with_grid(src)))

    def test_bad_enum_values_are_rejected(self):
        for field, value in (("path", "mqtt?"), ("native_sign", "positive"), ("scale_to_w", 0), ("cadence_s", -1)):
            with self.subTest(field=field):
                src = dict(VERIFIED_GRID, needed=None, **{field: value})
                self.assertTrue(ec.mapping_errors(self.with_grid(src)))

    def test_to_contract_w_applies_scale_and_sign(self):
        self.assertEqual(ec.to_contract_w(-1.5, dict(VERIFIED_GRID)), 1500)
        self.assertEqual(ec.to_contract_w(2.0, dict(VERIFIED_GRID, native_sign="same_as_contract")), 2000)

    def test_to_contract_w_refuses_unverified_source(self):
        with self.assertRaises(ValueError):
            ec.to_contract_w(1, MAPPING["sources"]["grid_power"])


if __name__ == "__main__":
    unittest.main()
