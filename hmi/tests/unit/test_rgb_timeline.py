"""Only device timestamps determine whether an RGB mismatch overlaps work."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
from rgb_timeline import correlate  # noqa: E402


def row(i, us, kind, duration=0, fields="a=0 b=0"):
    return f"UART prefix HMI_EVT id={i} us={us} page=Energy kind={kind} seq=49 dur_us={duration} {fields}"


def summary(i=1):
    return (f"HMI_HISTORY id={i} us=4000000 dur_us=3900000 init=1 retry=0 pages=89 "
            "bytes=22750 write_us=374000 max_us=18000 slow=1 index=1 result=0 "
            "omitted=85 refresh_omitted=84 slow_refresh=90 max_refresh_us=40000 dropped=0")


class RgbTimelineTests(unittest.TestCase):
    def test_summary_is_independent_of_event_delivery_and_page_timings(self):
        data = [summary(), row(1, 200000, "rgb", fields="eof=23 expected=24"),
                row(2, 4000000, "nvs_history", 4000, "bytes=32 ok=1").replace("seq=49", "seq=1")]
        result = correlate(data, 0)
        cycle, = result["history_cycles"]
        self.assertEqual((cycle["id"], cycle["bytes"], cycle["write_us"]), (1, 22750, 374000))
        self.assertFalse(result["warnings"])
        self.assertFalse(result["anomalies"][0]["context"])  # a pause is not a write
        self.assertEqual(result["event_count"], 2)
        self.assertEqual(correlate([summary()], 0)["history_cycles"], [cycle])

    def test_summary_loss_bad_line_and_boot_boundary(self):
        data = [summary(), "HMI_HISTORY id=2", summary(3).replace("dropped=0", "dropped=1")]
        result = correlate(data, 0)
        self.assertEqual([x["id"] for x in result["history_cycles"]], [1, 3])
        self.assertEqual(len(result["warnings"]), 3)
        for tail in (summary(), "ESP-ROM:esp32s3"):
            with self.assertRaises(ValueError):
                correlate([summary(), tail], 0)

    def test_intervals_and_signed_distance(self):
        capture = [
            "HMI_RGB seq=13 bad=1 longest=1",
            row(1, 2000, "page"),
            row(2, 9000, "slot", 12, "steps=1 utc=1"),
            row(3, 10000, "rgb", fields="eof=0 expected=24"),
            row(4, 10200, "refresh", 300, "slow=0 render_us=150"),
            row(5, 12000, "chart", 1000, "scroll=1 animate=1"),
            row(6, 20000, "nvs_history", 18000, "bytes=32 ok=1"),
        ]
        result = correlate(capture, 1000)
        self.assertFalse(result["warnings"])
        fault, = result["anomalies"]
        self.assertEqual((fault["seq"], fault["eof"], fault["expected"]), (49, 0, 24))
        self.assertEqual([(r["kind"], r["distance_us"]) for r in fault["context"]],
                         [("slot", -1000), ("refresh", 0), ("chart", 1000), ("nvs_history", 0)])

    def test_missing_and_mixed_captures(self):
        data = [row(3, 13, "page"), "HMI_EVT_LOSS dropped=3", "HMI_EVT id=4 us=x",
                row(5, 30, "rgb", fields="eof=23 expected=24")]
        result = correlate(data, 0)
        self.assertEqual(len(result["warnings"]), 3)
        self.assertEqual(len(result["anomalies"]), 1)
        for tail in (row(1, 4, "page"), "HMI_PANEL pclk_hz=16000000"):
            with self.assertRaises(ValueError):
                correlate(data + [tail], 0)
        with self.assertRaises(ValueError):
            correlate(["HMI_RGB seq=4 bad=2 longest=1"], 0)
