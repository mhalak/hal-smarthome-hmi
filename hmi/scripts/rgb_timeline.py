"""Correlate one boot's HMI_EVT records on the monotonic device clock."""
import argparse
from bisect import bisect_left, bisect_right
import json
from pathlib import Path
import re


FIELDS = {
    "page": ("a", "b"), "rebase": ("a", "b"), "slot": ("steps", "utc"),
    "chart": ("scroll", "animate"), "paint": ("first", "width"),
    "refresh": ("slow", "render_us"), "rgb": ("eof", "expected"),
    **{f"nvs_{name}": ("bytes", "ok") for name in ("config", "history", "record", "ui")},
}


def parse_event(payload):
    fields = {}
    for pair in payload.split():
        key, sep, value = pair.partition("=")
        if not sep or key in fields or not re.fullmatch(r"[a-zA-Z0-9_]+", value):
            raise ValueError
        fields[key] = value if key in ("kind", "page") else int(value)
    if set(fields) != {"id", "us", "page", "kind", "seq", "dur_us", *FIELDS[fields["kind"]]}:
        raise ValueError
    return fields


def correlate(lines, window_us):
    if window_us < 0:
        raise ValueError("A nonnegative time window is required")
    warnings, events = [], []
    for line_no, line in enumerate(lines, 1):
        line = re.sub(r"\x1b\[[\d;]*m", "", line)
        if events and re.search(r"\b(?:HMI_PANEL|ESP-ROM|System startup: reset reason)", line):
            raise ValueError(f"Split the capture by boot at line {line_no}")
        if "HMI_EVT_LOSS" in line:
            count = re.search(r"\bdropped=(\d+)", line)
            warnings.append(f"Line {line_no}: device dropped {count[1] if count else '?'} events since boot")
            continue
        match = re.search(r"\bHMI_EVT\b(.*)", line)
        if not match:
            continue
        try:
            event = parse_event(match[1])
        except (ValueError, KeyError):
            warnings.append(f"Line {line_no}: malformed event")
            continue
        if events:
            previous = events[-1]["id"]
            if event["id"] != (previous + 1) % (1 << 32):
                if event["id"] <= previous:
                    raise ValueError(f"Check boot boundary or repeated lines at line {line_no}")
                warnings.append(f"Line {line_no}: gap after event {previous}")
        events.append(event)
    if not events:
        raise ValueError("No timeline events found. Aggregate RGB counts alone cannot locate a fault.")

    faults = [dict(e, context=[]) for e in events if e["kind"] == "rgb"]
    times = [e["us"] for e in faults]
    for event in events:
        if event["kind"] == "rgb":
            continue
        end = event["us"]
        start = end - event["dur_us"]
        # A long write may finish well after the scan or UART output.
        left = bisect_left(times, start - window_us)
        right = bisect_right(times, end + window_us)
        for fault in faults[left:right]:
            at = fault["us"]
            distance = end - at if end < at else max(0, start - at)
            fault["context"].append(dict(event, distance_us=distance))
    return {"event_count": len(events), "warnings": warnings, "anomalies": faults}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--window-ms", type=int, default=100, help="include work this close to each anomaly")
    args = parser.parse_args()
    try:
        with args.capture.open(encoding="utf-8-sig", errors="replace") as stream:
            print(json.dumps(correlate(stream, args.window_ms * 1000), indent=2))
    except (ValueError, OSError) as exc:
        parser.exit(1, f"{exc}\n")
