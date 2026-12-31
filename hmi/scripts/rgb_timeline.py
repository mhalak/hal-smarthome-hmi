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


HISTORY_FIELDS = set("id us dur_us init retry pages bytes write_us max_us slow index result "
                     "omitted refresh_omitted slow_refresh max_refresh_us dropped".split())


def parse_fields(payload):
    fields = {}
    for pair in payload.split():
        key, sep, value = pair.partition("=")
        if not sep or key in fields or not re.fullmatch(r"[a-zA-Z0-9_]+", value):
            raise ValueError
        fields[key] = value if key in ("kind", "page") else int(value)
    return fields


def parse_event(payload):
    fields = parse_fields(payload)
    if set(fields) != {"id", "us", "page", "kind", "seq", "dur_us", *FIELDS[fields["kind"]]}:
        raise ValueError
    return fields


def correlate(lines, window_us):
    if window_us < 0:
        raise ValueError("A nonnegative time window is required")
    warnings, events, cycles = [], [], []
    for line_no, line in enumerate(lines, 1):
        line = re.sub(r"\x1b\[[\d;]*m", "", line)
        if (events or cycles) and re.search(r"\b(?:HMI_PANEL|ESP-ROM|System startup: reset reason)", line):
            raise ValueError(f"Split the capture by boot at line {line_no}")
        if "HMI_EVT_LOSS" in line:
            count = re.search(r"\bdropped=(\d+)", line)
            warnings.append(f"Line {line_no}: device dropped {count[1] if count else '?'} events since boot")
            continue
        match = re.search(r"\b(HMI_EVT|HMI_HISTORY)\b(.*)", line)
        if not match:
            continue
        history = match[1] == "HMI_HISTORY"
        records = cycles if history else events
        label = "history cycle" if history else "event"
        try:
            if history:
                event = parse_fields(match[2])
                if (set(event) != HISTORY_FIELDS or event["init"] > 1 or event["retry"] > 1
                        or event["index"] > 2 or event["id"] >= 1 << 32):
                    raise ValueError
            else:
                event = parse_event(match[2])
        except (ValueError, KeyError):
            warnings.append(f"Line {line_no}: malformed {label}")
            continue
        if records:
            previous = records[-1]["id"]
            if event["id"] != (previous + 1) % (1 << 32):
                if event["id"] <= previous:
                    raise ValueError(f"Check boot boundary or repeated lines at line {line_no}")
                warnings.append(f"Line {line_no}: gap after {label} {previous}")
        if history and event["dropped"]:
            warnings.append(f"Line {line_no}: device dropped {event['dropped']} events during history save")
        records.append(event)
    if not events and not cycles:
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
    return {"event_count": len(events), "warnings": warnings, "anomalies": faults,
            "history_cycles": cycles}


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
