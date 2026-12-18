#!/usr/bin/env python3
"""Summarize HMI_PERF / HMI_PERF_DETAIL serial captures per scenario (#114).

Operators mark scenario boundaries by adding a line ``SCENARIO <name>`` to the capture. Interval
histograms of all windows of a scenario are summed before nearest-rank percentiles are computed;
percentiles of single windows are never averaged. Malformed lines, reboots, gaps, counter resets
and missing samples are reported, never silently dropped.
"""
import argparse
import json
import math
import re
import statistics
import sys

BINS = 100
UI_KEYS = ("ui_cb", "ui_draw", "ui_phase", "ui_rect", "ui_area", "ui_full", "ui_chart", "ui_skip")
SPAN_KEYS = ("render_us", "flush_us", "wait_us", "gmr_us", "hadd_us", "hview_us", "henc_us", "apply_us")
LINE = re.compile(r"\bHMI_PERF(_DETAIL)?\s+(.*)$")
MARK = re.compile(r"\bSCENARIO\s+(\S+)")


def percentile(bins, samples, max_us, pct):
    """Nearest rank on the upper bin edge, clamped to the exact maximum."""
    if not samples:
        return 0
    rank = -(-samples * pct // 100)
    seen = 0
    for index, count in enumerate(bins):
        seen += count
        if seen >= rank:
            upper = max_us if index == BINS else (index + 1) * 1000
            return min(upper, max_us)
    return max_us


def parse_fields(text):
    fields = {}
    for token in text.split():
        key, sep, value = token.partition("=")
        if not sep or not key or key in fields:
            return None
        fields[key] = value
    return fields


def parse_uint(value):
    if value is None or not value.isdigit():
        raise ValueError(value)
    return int(value)


def parse_hist(value):
    bins = [0] * (BINS + 1)
    if value == "-":
        return bins
    for item in value.split(","):
        index, sep, count = item.partition(":")
        if not sep:
            raise ValueError(item)
        index, count = parse_uint(index), parse_uint(count)
        if index > BINS:
            raise ValueError(item)
        bins[index] += count
    return bins


def parse_detail(fields):
    """Return None for an unmeasured ('na') window, else a dict; raise ValueError if malformed."""
    if fields.get("ivl_n") == "na":
        return None
    p50, p95, p99, mx = (parse_uint(v) for v in fields["ivl_us"].split("/"))
    bins = parse_hist(fields["ihist"])
    detail = {"samples": parse_uint(fields["ivl_n"]), "max_us": mx, "bins": bins,
              "overflow": parse_uint(fields["ivl_over"]), "idle_gaps": parse_uint(fields["idle_gaps"])}
    if sum(bins) != detail["samples"] or bins[BINS] != detail["overflow"]:
        raise ValueError("histogram does not match counts")
    # Work counters and spans are optional (older captures, builds without the counters): "na" or
    # absent means unavailable and is never read as zero.
    detail["ui"] = {k: parse_uint(fields[k]) for k in UI_KEYS if k in fields and fields[k] != "na"}
    detail["spans"] = {}
    for key in SPAN_KEYS:
        if key in fields and fields[key] != "na":
            total, count, peak = (parse_uint(v) for v in fields[key].split("/"))
            detail["spans"][key] = (total, count, peak)
    return detail


def new_scenario():
    return {"windows": 0, "samples": 0, "overflow": 0, "idle_gaps": 0, "max_us": 0,
            "bins": [0] * (BINS + 1), "fps": [], "unmeasured": 0, "ui": {}, "spans": {}}


SAMPLE = re.compile(r"\bHMI_SAMPLE\s+(.*)$")


def add_sample(records, text):
    fields = parse_fields(text)
    if not fields or fields.get("name") not in ("tasks", "state", "internal", "psram"):
        raise ValueError("sampling record")
    name = fields["name"]
    if name in records:
        records[name] = None
        raise ValueError("duplicate sampling record")
    values = {key: parse_uint(fields[key]) for key in ("n", "sum_us", "max_us", "at_us")}
    if max(values.values()) > 0xffffffff:
        raise ValueError("sampling range")
    records[name] = values if values["n"] else None


def summarize(lines, timeline=False):
    scenarios, order = {}, []
    stats = {"lines": 0, "malformed": 0, "reboots": 0, "gaps": 0, "counter_resets": 0}
    current = "unlabeled"
    last_up = last_frames = None
    boot_steps = []
    pending_up, records = None, {}

    def scenario():
        if current not in scenarios:
            scenarios[current] = new_scenario()
            if timeline:
                scenarios[current]["timeline"] = []
            order.append(current)
        return scenarios[current]

    for raw in lines:
        mark = MARK.search(raw)
        if mark:
            pending_up = None
            current = mark.group(1)
            continue
        if timeline and (sample := SAMPLE.search(raw)):
            stats["lines"] += 1
            try:
                if pending_up is None:
                    raise ValueError("orphan sampling record")
                add_sample(records, sample.group(1))
            except (KeyError, ValueError):
                stats["malformed"] += 1
            continue
        match = LINE.search(raw)
        if not match:
            continue
        stats["lines"] += 1
        fields = parse_fields(match.group(2))
        try:
            if fields is None:
                raise ValueError("token")
            up = None if fields["up_s"] == "na" else parse_uint(fields["up_s"])
            detail = parse_detail(fields) if match.group(1) else None
            fps = None
            frames = None
            if not match.group(1):
                if fields["fps"] != "na":
                    fps = float(fields["fps"])
                    if not math.isfinite(fps) or fps < 0:
                        raise ValueError("fps")
                    frames = parse_uint(fields["frames"])
        except (KeyError, ValueError):
            pending_up = None
            stats["malformed"] += 1
            continue
        if up is not None:
            if last_up is not None and up < last_up:
                stats["reboots"] += 1
                last_frames = None
                boot_steps.clear()
            elif last_up is not None and up > last_up:
                step = up - last_up
                if boot_steps and step > 1.5 * statistics.median(boot_steps):
                    stats["gaps"] += 1
                else:
                    boot_steps.append(step)
            last_up = up
        # Firmware emits PERF, zero or more SAMPLE records, then DETAIL with the same uptime.
        if timeline and not match.group(1):
            pending_up, records = up, {}
        target = scenario()
        if match.group(1):
            if timeline:
                paired = pending_up is not None and pending_up == up
                target["timeline"].append({
                    "up_s": up, "max_us": detail["max_us"] if detail else None,
                    "ui_chart": detail["ui"].get("ui_chart") if detail else None,
                    "sampling": records if paired else {},
                })
                pending_up = None
            if detail is None:
                target["unmeasured"] += 1
                continue
            target["windows"] += 1
            for key in ("samples", "overflow", "idle_gaps"):
                target[key] += detail[key]
            target["max_us"] = max(target["max_us"], detail["max_us"])
            target["bins"] = [a + b for a, b in zip(target["bins"], detail["bins"])]
            for key, value in detail["ui"].items():
                target["ui"][key] = target["ui"].get(key, 0) + value
            for key, (total, count, peak) in detail["spans"].items():
                old = target["spans"].get(key, (0, 0, 0))
                target["spans"][key] = (old[0] + total, old[1] + count, max(old[2], peak))
        elif fps is not None:
            if last_frames is not None and frames < last_frames:
                stats["counter_resets"] += 1
            last_frames = frames
            target["fps"].append(fps)
    out = []
    for name in order:
        s = scenarios[name]
        row = {"scenario": name, "windows": s["windows"], "unmeasured_windows": s["unmeasured"],
               "samples": s["samples"], "overflow": s["overflow"], "idle_gaps": s["idle_gaps"],
               "max_us": s["max_us"], "fps_median": statistics.median(s["fps"]) if s["fps"] else None}
        if timeline:
            row["timeline"] = s["timeline"]
        row["ui"] = s["ui"]
        row["spans"] = {k: {"sum_us": t, "count": c, "mean_us": (t // c if c else None), "max_us": m}
                        for k, (t, c, m) in s["spans"].items()}
        for pct in (50, 95, 99):
            row[f"p{pct}_us"] = percentile(s["bins"], s["samples"], s["max_us"], pct)
        out.append(row)
    return {"scenarios": out, **stats}


def render(summary):
    rows = ["| Scenario | Windows | Samples | P50 us | P95 us | P99 us | Max us | Overflow | Idle gaps | Median fps |",
            "|---|---|---|---|---|---|---|---|---|---|"]
    for s in summary["scenarios"]:
        fps = "n/a" if s["fps_median"] is None else f"{s['fps_median']:.1f}"
        rows.append(f"| {s['scenario']} | {s['windows']} | {s['samples']} | {s['p50_us']} | {s['p95_us']} | "
                    f"{s['p99_us']} | {s['max_us']} | {s['overflow']} | {s['idle_gaps']} | {fps} |")
    rows.append("")
    for s in summary["scenarios"]:
        if s["ui"] or s["spans"]:
            ui = " ".join(f"{k}={v}" for k, v in s["ui"].items()) or "n/a"
            spans = " ".join(f"{k}={v['sum_us']}/{v['count']}/{v['max_us']}" for k, v in s["spans"].items()) or "n/a"
            rows.append(f"{s['scenario']}: counters {ui}; spans (sum us/count/max us) {spans}")
    rows.append("")
    rows.append("Lines {lines}, malformed {malformed}, reboots {reboots}, gaps {gaps}, "
                "counter resets {counter_resets}".format(**summary))
    missing = sum(s["unmeasured_windows"] for s in summary["scenarios"])
    rows.append(f"Unmeasured windows {missing}")
    return "\n".join(rows)


def main(argv=None, stdout=None):
    stdout = stdout or sys.stdout
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("log", help="serial capture file ('-' for standard input)")
    parser.add_argument("--json", action="store_true", help="print JSON instead of a table")
    parser.add_argument("--timeline", action="store_true", help="include per-window sampling records in JSON")
    args = parser.parse_args(argv)
    if args.log == "-":
        summary = summarize(sys.stdin, args.timeline)
    else:
        with open(args.log, encoding="utf-8", errors="replace") as handle:
            summary = summarize(handle, args.timeline)
    stdout.write((json.dumps(summary, indent=2) if args.json or args.timeline else render(summary)) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
