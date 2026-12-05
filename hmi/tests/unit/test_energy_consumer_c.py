"""Run shared energy v1 fixtures against the portable C consumer.

Host check only: the fixture adapter decodes JSON in Python. The embedded
wire decoder and LVGL integration are deliberately out of scope.
"""
import json
import math
import os
from datetime import datetime
from pathlib import Path
import shlex
import subprocess
import tempfile
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools"))
from energy_contract import snapshot_errors  # noqa: E402  envelope rules of contract v1
FIXTURES = ROOT / "shared/fixtures/energy/v1"
INCLUDE = ROOT / "hmi/firmware/components/application/energy"


def number(value):
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return "NAN"
    try:
        v = float(value)
    except OverflowError:
        return "NAN"
    return repr(v) if math.isfinite(v) else "NAN"


def timestamp(value):
    if not isinstance(value, str):
        return "NAN"
    try:
        dt = datetime.fromisoformat(value.replace("Z", "+00:00"))
        return number(dt.timestamp()) if dt.tzinfo is not None else "NAN"
    except (ValueError, OverflowError, OSError):
        return "NAN"


def measurement(value):
    if value is None:
        return "{.quality=ENERGY_ABSENT}"
    if not isinstance(value, dict):
        return "{.quality=ENERGY_BAD}"
    quality = {"good": "ENERGY_GOOD", "unavailable": "ENERGY_UNAVAILABLE"}.get(
        value.get("quality"), "ENERGY_BAD")
    return ("{.quality=%s,.watts=%s,.sampled_at=%s,.unit_watts=%s}" %
            (quality, number(value.get("value")), timestamp(value.get("sampled_at")),
             "true" if value.get("unit") == "W" else "false"))


def case(fixture):
    snapshot = fixture["snapshot"]
    cfg = fixture["config"]
    expected = fixture["expect"]
    name = json.dumps(fixture["name"])
    # The embedded decoder must reject a malformed envelope (unknown fields or
    # measurements, missing/naive sent_at, wrong contract) as a whole; it then
    # hands the evaluator an unsupported snapshot, which invalidates every reading.
    kind = ("ENERGY_NO_SNAPSHOT" if snapshot is None else
            "ENERGY_UNSUPPORTED" if snapshot_errors(snapshot)
            else "ENERGY_V1")
    ms = (snapshot or {}).get("measurements", {})
    fields = ",".join("." + k + "=" + measurement(ms.get(k + "_power"))
                      for k in ("pv", "grid", "house"))
    config = (timestamp(fixture["now"]), number(cfg["stale_after_s"]),
              number(cfg["max_skew_s"]), str(cfg["battery"] == "absent").lower(),
              str(cfg.get("same_ac_boundary", True)).lower())
    lines = [
        "{",
        "energy_snapshot_t s={.kind=%s,%s};" % (kind, fields),
        "energy_config_t c={.now=%s,.stale_after_s=%s,.max_skew_s=%s,"
        ".battery_absent=%s,.same_ac_boundary=%s};" % config,
        "energy_result_t r=energy_evaluate(s,c);",
    ]
    for key in ("pv", "grid", "house"):
        exp = expected[key]
        lines.append('check(r.%s.state==ENERGY_%s,%s,"%s state");' %
                     (key, exp["state"].upper(), name, key))
        condition = ("isnan(r.%s.watts)" % key if exp["value_w"] is None else
                     "fabs(r.%s.watts-(%s))<1e-8" % (key, number(exp["value_w"])))
        lines.append('check(%s,%s,"%s value");' % (condition, name, key))
    lines += [
        'check(r.house_source==ENERGY_SOURCE_%s,%s,"house source");' %
        (expected["house"]["source"].upper(), name),
        'check(r.grid_flow==ENERGY_FLOW_%s,%s,"grid flow");' %
        (expected["flow"]["grid"].upper(), name),
        "}",
    ]
    return "\n".join(lines)


class EnergyConsumerTests(unittest.TestCase):
    def test_shared_contract_and_boundary_guard(self):
        fixtures = [json.loads(p.read_text(encoding="utf-8"))
                    for p in sorted(FIXTURES.glob("*.json"))]
        self.assertTrue(fixtures, "shared fixtures missing")
        derived = next(f for f in fixtures if f["expect"]["house"]["source"] == "derived")
        guard = json.loads(json.dumps(derived))
        guard["name"] = "unverified_ac_boundary_blocks_derivation"
        guard["config"]["same_ac_boundary"] = False
        guard["expect"]["house"] = {"state": "missing", "value_w": None, "source": "none"}
        fixtures.append(guard)
        source = """
#include <stdio.h>
#include <stdlib.h>
#include "energy_consumer.h"
static void check(int ok,const char *name,const char *field) {
    if (!ok) { fprintf(stderr,"%s: %s\\n",name,field); exit(1); }
}
int main(void) {
""" + "\n".join(case(f) for f in fixtures) + "\nreturn 0;\n}\n"
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "fixture_runner.c"
            exe = Path(tmp) / ("fixture_runner.exe" if os.name == "nt" else "fixture_runner")
            src.write_text(source, encoding="utf-8")
            cmd = shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(INCLUDE), str(src), "-lm", "-o", str(exe)]
            subprocess.run(cmd, check=True, capture_output=False)
            subprocess.run([str(exe)], check=True)
        print(f"C energy consumer: {len(fixtures)}/{len(fixtures)} cases passed")
