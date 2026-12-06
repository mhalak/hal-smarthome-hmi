"""Regression tests for merge threshold boundary and missing coverage."""
import unittest

from tools.measure_coverage import check_line_threshold


class CoverageGateTests(unittest.TestCase):
    def test_exact_threshold_passes(self):
        self.assertEqual(check_line_threshold({"native": (90, 100), "python": (9, 10)}), [])

    def test_below_threshold_fails_even_if_rounded_to_ninety(self):
        failures = check_line_threshold({"native": (89999, 100000), "python": (100, 100)})
        self.assertEqual(len(failures), 1)
        self.assertIn("native", failures[0])

    def test_missing_and_invalid_measurements_fail(self):
        failures = check_line_threshold({"missing": (0, 0), "invalid": (101, 100), "negative": (-1, 100)})
        self.assertEqual(len(failures), 3)

    def test_each_scope_must_pass(self):
        self.assertEqual(len(check_line_threshold({"native": (999, 1000), "javascript": (8, 10)})), 1)
