#!/usr/bin/env python3
"""Read one UART capture. HMI_TRACE is sparse, so never derive FPS from it."""
import argparse
import json
import re


def counters():
    return dict(slots=0, over50=0, at_least100=0, slot_over50=0, slot_at_least100=0,
                no_slot_at_least100=0, chart_over50=0, worst=None)


def summary(lines):
    out = dict(kw=counters(), amps=counters(), excluded=0, warnings=[])
    last = None
    for number, line in enumerate(lines, 1):
        if "HMI_TRACE_DROPPED" in line:
            out["warnings"].append(f"Line {number}: trace overflow")
        if "HMI_TRACE " not in line:
            continue
        row = dict((k, int(v)) for k, v in re.findall(r"([a-z_]+)=(\d+)\b", line))
        fields = "end_us gap_us mode active slot_us view_us buckets reduce_us render_us chart_us charts"
        if not all(k in row for k in fields.split()) or row["mode"] > 2 or row["active"] > 1:
            out["warnings"].append(f"Line {number}: invalid event")
            continue
        end, gap = row["end_us"], row["gap_us"]
        if last is not None and end <= last:
            out["warnings"].append(f"Line {number}: time reset or duplicate, split capture")
        last = end
        if not row["mode"] or not row["active"]:
            out["excluded"] += 1
            continue
        c = out["kw" if row["mode"] == 1 else "amps"]
        slot = bool(row["slot_us"])
        c["slots"] += slot
        if gap <= 50000:
            continue
        c["over50"] += 1
        c["slot_over50"] += slot
        c["chart_over50"] += bool(row["charts"])
        if gap >= 100000:
            c["at_least100"] += 1
            c["slot_at_least100" if slot else "no_slot_at_least100"] += 1
        if not c["worst"] or c["worst"]["gap_us"] < gap:
            row["render_to_end_us"] = end - row["render_us"]
            row["pre_render_us"] = gap - row["render_to_end_us"]
            c["worst"] = row
    if last is None:
        out["warnings"].append("No trace records. Check the build and capture duration.")
    return out


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=argparse.FileType("r", encoding="utf-8", errors="replace"))
    print(json.dumps(summary(parser.parse_args().capture), indent=2))
