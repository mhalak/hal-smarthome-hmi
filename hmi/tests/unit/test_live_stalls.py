"""Correlate UART markers without treating static pages as animation stalls."""
import importlib.util
import unittest
from pathlib import Path

path = Path(__file__).resolve().parents[2] / "scripts/live_stalls.py"
spec = importlib.util.spec_from_file_location("live_stalls", path)
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)


def event(end, gap, slot=0, mode=1, active=1, charts=0):
    return (f"I (42) hmi_perf: HMI_TRACE end_us={end} gap_us={gap} mode={mode} "
            f"active={active} slot_us={slot} view_us=0 buckets=1 reduce_us=48 "
            f"render_us={end-16000} chart_us=0 charts={charts}")


class TestStalls(unittest.TestCase):
    def test_overlap_and_exclusions(self):
        r = tool.summary([event(200000, 153800, 70000, charts=3),
                          event(260000, 60000), event(400000, 140000, mode=2),
                          event(600000, 200000, mode=0), event(900000, 300000, active=0),
                          event(950000, 50000, 911111)])
        self.assertEqual(r["excluded"], 2)
        kw = r["kw"]
        self.assertEqual((kw["slots"], kw["over50"], kw["at_least100"]), (2, 2, 1))
        self.assertEqual((kw["slot_over50"], kw["slot_at_least100"]), (1, 1))
        self.assertEqual(kw["chart_over50"], 1)
        self.assertEqual(r["amps"]["no_slot_at_least100"], 1)
        self.assertEqual(kw["worst"]["render_to_end_us"], 16000)
        self.assertEqual(kw["worst"]["pre_render_us"], 137800)
        self.assertEqual(r["warnings"], [])

    def test_incomplete(self):
        r = tool.summary(["boot", "HMI_TRACE end_us=bad", "HMI_TRACE_DROPPED total=1",
                          event(120000, 90000), event(110000, 60000)])
        self.assertEqual(len(r["warnings"]), 3)
        self.assertTrue(tool.summary([])["warnings"])
