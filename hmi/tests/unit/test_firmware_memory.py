"""Regression tests for the live firmware's link-time internal RAM budget."""

from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))

from check_firmware_memory import check_internal_dram  # noqa: E402


def linker_map(heap_start):
    return (
        "Memory Configuration\n"
        "dram0_0_seg  0x3fc88000  0x00053700  rw\n"
        "Linker script and memory map\n"
        f"                {heap_start:#x}  _heap_start = _heap_low_start\n"
    )


class FirmwareMemoryTests(unittest.TestCase):
    def test_psram_history_leaves_enough_internal_dram(self):
        self.assertEqual(check_internal_dram(linker_map(0x3FCB28D0)), 167472)

    def test_internal_history_regression_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "151272.*163840"):
            check_internal_dram(linker_map(0x3FCB6818))

    def test_exact_budget_passes(self):
        self.assertEqual(check_internal_dram(linker_map(0x3FCB3700)), 160 * 1024)

    def test_missing_map_fields_are_rejected(self):
        with self.assertRaisesRegex(ValueError, "dram0_0_seg.*_heap_start"):
            check_internal_dram("Linker script and memory map\n")

    def test_heap_start_outside_internal_dram_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "outside"):
            check_internal_dram(linker_map(0x3C000000))
