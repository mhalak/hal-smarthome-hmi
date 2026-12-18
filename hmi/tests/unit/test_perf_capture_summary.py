"""Host summarizer for HMI_PERF / HMI_PERF_DETAIL captures (#114)."""
import importlib.util
import io
import json
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[2] / "scripts/perf_capture_summary.py"
spec = importlib.util.spec_from_file_location("perf_capture_summary", SCRIPT)
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)


def detail(up, bins, over=0, idle=0, mx=None, p="0/0/0"):
    n = sum(bins.values())
    hist = ",".join(f"{k}:{v}" for k, v in sorted(bins.items())) or "-"
    mx = mx if mx is not None else (max(bins) * 1000 + 500 if bins else 0)
    return (f"I (1) hmi_perf: HMI_PERF_DETAIL up_s={up} ivl_n={n} ivl_us={p}/{mx} ivl_over={over} "
            f"idle_gaps={idle} ihist={hist}")


def with_ui(line, extra):
    return line + " " + extra


def perf(up, fps="30.0", frames=100):
    return f"I (1) hmi_perf: HMI_PERF up_s={up} sys=ready fps={fps} frame_ms=8/21/120 slow=0 frames={frames}"


class SummaryTests(unittest.TestCase):
    def test_sampling_windows_match_firmware_order_and_keep_wrap_timestamp(self):
        tasks = "HMI_SAMPLE name=tasks n=2 sum_us=15 max_us=12 at_us=0"
        state = "HMI_SAMPLE name=state n=0 sum_us=0 max_us=0 at_us=0"
        lines = ["SCENARIO live", perf(5), tasks, state,
                 detail(5, {100: 1}, over=1, mx=154000) + " ui_chart=1",
                 perf(10), detail(10, {4: 1}) + " ui_chart=0"]
        self.assertNotIn("timeline", tool.summarize(lines)["scenarios"][0])
        a, b = tool.summarize(lines, timeline=True)["scenarios"][0]["timeline"]
        self.assertEqual((a["up_s"], a["max_us"], a["ui_chart"]), (5, 154000, 1))
        self.assertEqual(a["sampling"]["tasks"], {"n": 2, "sum_us": 15, "max_us": 12, "at_us": 0})
        self.assertIsNone(a["sampling"]["state"])
        self.assertEqual((b["ui_chart"], b["sampling"]), (0, {}))

    def test_missing_and_invalid_records_cannot_cross_windows(self):
        line = "HMI_SAMPLE name=tasks n=1 sum_us=5 max_us=5 at_us=100"
        for boundary in ([perf(10)], ["SCENARIO other"], [], [perf(10), line.replace("n=1", "n=x")],
                         [perf(10), line, "HMI_PERF_DETAIL bad"]):
            s = tool.summarize([perf(5), line, *boundary, detail(10, {1: 1})], timeline=True)
            window = s["scenarios"][-1]["timeline"][0]
            self.assertEqual(window["sampling"], {})
            self.assertIsNone(window["ui_chart"])
        duplicate = tool.summarize([perf(5), line, line, detail(5, {1: 1})], timeline=True)
        self.assertEqual(duplicate["malformed"], 1)
        self.assertEqual(duplicate["scenarios"][0]["timeline"][0]["sampling"], {"tasks": None})

    def test_reject_nonfinite_rates_duplicate_fields_and_reset_cadence_on_boot(self):
        s = tool.summarize([perf(1, "nan"), perf(1, "inf"), perf(1) + " frames=23",
                            perf(10), perf(11), perf(1), perf(6), perf(11)])
        self.assertEqual((s["malformed"], s["gaps"], s["reboots"]), (3, 0, 1))

    def test_histograms_combine_before_percentiles(self):
        # Two windows: 90 samples in 10 ms, then 10 samples in 50 ms. Combined P95 is in the 50 ms bin;
        # averaging the per-window P95 values (11 ms and 51 ms) would give 31 ms.
        s = tool.summarize(["SCENARIO energy_kw", detail(10, {10: 90}), detail(20, {50: 10})])
        row = s["scenarios"][0]
        self.assertEqual((row["scenario"], row["windows"], row["samples"]), ("energy_kw", 2, 100))
        self.assertEqual((row["p50_us"], row["p95_us"], row["p99_us"], row["max_us"]),
                         (11000, 50500, 50500, 50500))
        self.assertEqual(s["malformed"], 0)

    def test_counters_and_spans_are_summed_and_na_stays_unavailable(self):
        ui = ("ui_cb=10 ui_draw=11 ui_phase=9 ui_rect=40 ui_area=1000 ui_full=1 ui_chart=2 ui_skip=30 render_us=800/10/200 "
              "flush_us=na wait_us=0/0/0 gmr_us=300/1/300 hadd_us=na hview_us=na henc_us=na apply_us=900/1/900")
        ui2 = ui.replace("ui_cb=10", "ui_cb=5").replace("render_us=800/10/200", "render_us=100/2/500")
        s = tool.summarize(["SCENARIO a", with_ui(detail(1, {10: 1}), ui), with_ui(detail(2, {10: 1}), ui2),
                            "SCENARIO old", detail(3, {10: 1}),
                            "SCENARIO off", with_ui(detail(4, {10: 1}), "ui=na render_us=na")])
        a, old, off = s["scenarios"]
        self.assertEqual((a["ui"]["ui_cb"], a["ui"]["ui_area"], a["ui"]["ui_chart"], a["ui"]["ui_skip"]), (15, 2000, 4, 60))
        self.assertEqual(a["spans"]["render_us"], {"sum_us": 900, "count": 12, "mean_us": 75, "max_us": 500})
        self.assertEqual(a["spans"]["wait_us"]["mean_us"], None)           # observed, but no sample yet
        self.assertNotIn("flush_us", a["spans"])                          # na is not zero
        self.assertEqual((old["ui"], old["spans"], off["ui"], off["spans"]), ({}, {}, {}, {}))
        self.assertEqual(s["malformed"], 0)
        text = tool.render(s)
        self.assertIn("a: counters ui_cb=15", text)
        self.assertIn("render_us=900/12/500", text)
        self.assertNotIn("old: counters", text)
        bad = tool.summarize([with_ui(detail(1, {10: 1}), "ui_cb=-1"), with_ui(detail(2, {10: 1}), "gmr_us=1/2")])
        self.assertEqual(bad["malformed"], 2)

    def test_scenarios_default_label_and_order(self):
        s = tool.summarize([detail(5, {10: 1}), "SCENARIO a", detail(6, {20: 1}), "SCENARIO b",
                            detail(7, {30: 1}), "SCENARIO a", detail(8, {20: 1})])
        self.assertEqual([r["scenario"] for r in s["scenarios"]], ["unlabeled", "a", "b"])
        self.assertEqual(s["scenarios"][1]["samples"], 2)

    def test_overflow_idle_and_unmeasured(self):
        s = tool.summarize([detail(1, {100: 2, 5: 1}, over=2, idle=3, mx=150000),
                            "I (1) hmi_perf: HMI_PERF_DETAIL up_s=2 ivl_n=na ivl_us=na ivl_over=na "
                            "idle_gaps=na ihist=na",
                            detail(3, {})])
        row = s["scenarios"][0]
        self.assertEqual((row["overflow"], row["idle_gaps"], row["unmeasured_windows"], row["windows"]),
                         (2, 3, 1, 2))
        self.assertEqual(row["p99_us"], 150000)
        self.assertEqual(tool.percentile([0] * 101, 0, 0, 95), 0)

    def test_malformed_lines_are_counted(self):
        bad = [
            "HMI_PERF_DETAIL up_s=1 ivl_n=1 ivl_us=0/0/0/0 ivl_over=0 idle_gaps=0 ihist=5",   # no count
            "HMI_PERF_DETAIL up_s=1 ivl_n=1 ivl_us=0/0/0/0 ivl_over=0 idle_gaps=0 ihist=101:1",
            "HMI_PERF_DETAIL up_s=1 ivl_n=2 ivl_us=0/0/0/0 ivl_over=0 idle_gaps=0 ihist=5:1",  # sum mismatch
            "HMI_PERF_DETAIL up_s=x ivl_n=1 ivl_us=0/0/0/0 ivl_over=0 idle_gaps=0 ihist=5:1",
            "HMI_PERF_DETAIL up_s=1 ivl_n=1",                                                  # missing keys
            "HMI_PERF_DETAIL up_s=1 garbage",
            "HMI_PERF up_s=1 fps=-1.0 frames=3",
            "HMI_PERF up_s=1 fps=abc frames=3",
            "HMI_PERF up_s=1 fps=30.0 frames=-3",
        ]
        s = tool.summarize(bad + ["unrelated serial noise", detail(2, {5: 1})])
        self.assertEqual((s["lines"], s["malformed"]), (len(bad) + 1, len(bad)))
        self.assertEqual(s["scenarios"][0]["samples"], 1)

    def test_reboot_gap_and_counter_reset(self):
        lines = [perf(10, frames=100), perf(20, frames=200), perf(30, frames=300), perf(60, frames=400),
                 perf(5, frames=10),                     # reboot: uptime restarts
                 perf(15, frames=20), perf(25, frames=5),  # frame counter went backwards without reboot
                 "HMI_PERF up_s=na fps=na frames=na"]
        s = tool.summarize(lines)
        self.assertEqual((s["reboots"], s["gaps"], s["counter_resets"], s["malformed"]), (1, 1, 1, 0))
        self.assertEqual(s["scenarios"][0]["fps_median"], 30.0)

    def test_cli_table_json_and_stdin(self):
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "capture.txt"
            log.write_text("\n".join(["SCENARIO nav", detail(1, {33: 3}), perf(1)]) + "\n", encoding="utf-8")
            out = io.StringIO()
            self.assertEqual(tool.main([str(log)], out), 0)
            self.assertIn("| nav | 1 | 3 | 33500 | 33500 | 33500 | 33500 |", out.getvalue())
            self.assertIn("Unmeasured windows 0", out.getvalue())
            out = io.StringIO()
            tool.main([str(log), "--json"], out)
            self.assertEqual(json.loads(out.getvalue())["scenarios"][0]["samples"], 3)
            out = io.StringIO()
            tool.main([str(log), "--timeline"], out)
            self.assertEqual(json.loads(out.getvalue())["scenarios"][0]["timeline"][0]["max_us"], 33500)
            import sys
            old = sys.stdin
            sys.stdin = io.StringIO("SCENARIO s\n" + detail(1, {10: 1}) + "\n")
            try:
                out = io.StringIO()
                tool.main(["-"], out)
            finally:
                sys.stdin = old
            self.assertIn("| s | 1 | 1 |", out.getvalue())
        self.assertIn("n/a", tool.render({"scenarios": [{"scenario": "x", "windows": 0, "samples": 0,
            "p50_us": 0, "p95_us": 0, "p99_us": 0, "max_us": 0, "overflow": 0, "idle_gaps": 0,
            "fps_median": None, "unmeasured_windows": 0, "ui": {}, "spans": {}}], "lines": 0, "malformed": 0, "reboots": 0,
            "gaps": 0, "counter_resets": 0}))


if __name__ == "__main__":
    unittest.main()
