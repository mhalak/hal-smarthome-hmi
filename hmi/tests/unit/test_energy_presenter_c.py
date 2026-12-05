"""Drive the shared energy v1 fixtures through the on-device presentation path.

Compiles energy_presenter.h (evaluator + view-model mapping) on the host and
checks what the Energy screen would show for every fixture: display state,
watts, grid direction and that unavailable readings render as "-- kW", never
as zero. Also covers aging into stale, an unsynchronized device clock and the
no-producer boot state. LVGL and the transport are out of scope.
"""
import json
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

from test_energy_consumer_c import ROOT, FIXTURES, INCLUDE, measurement, number, timestamp
from energy_contract import snapshot_errors

STATES = {"missing": "MISSING", "valid": "VALID", "stale": "STALE", "invalid": "INVALID"}
DIRS = {"import": "IMPORT", "export": "EXPORT", "zero": "ZERO", "unknown": "UNKNOWN"}


def snapshot_literal(snapshot):
    if snapshot is None:
        return "NULL", ""
    kind = "ENERGY_UNSUPPORTED" if snapshot_errors(snapshot) else "ENERGY_V1"
    ms = snapshot.get("measurements", {}) if isinstance(snapshot, dict) else {}
    if not isinstance(ms, dict):
        ms = {}
    fields = ",".join("." + k + "=" + measurement(ms.get(k + "_power"))
                      for k in ("pv", "grid", "house"))
    return "&s", "energy_snapshot_t s={.kind=%s,%s};" % (kind, fields)


def block(name, snapshot, now, expect):
    """C block presenting `snapshot` at `now` and checking `expect`.

    expect: {pv|grid|house: (state, watts or None)}, optional "dir".
    """
    ptr, decl = snapshot_literal(snapshot)
    label = json.dumps(name)
    lines = ["{", decl, "energy_display_data_t d;",
             "energy_present(%s,%s,&d);" % (ptr, now),
             'check(!d.simulated&&d.consumer_count==0&&!d.consumers&&'
             'd.history_count==0&&!d.history,%s,"no synthetic data");' % label]
    for key in ("pv", "grid", "house"):
        state, watts = expect[key]
        lines.append('check(d.%s.state==ENERGY_DISPLAY_%s,%s,"%s state");'
                     % (key, STATES[state], label, key))
        lines.append("{char b[32];energy_format_power(b,sizeof b,d.%s);" % key)
        if watts is None:
            lines.append('check(!energy_display_valid(d.%s)&&strcmp(b,"-- kW")==0,%s,"%s unavailable");}'
                         % (key, label, key))
        else:
            lines.append('check(energy_display_valid(d.%s)&&fabs(d.%s.watts-(%s))<1e-8,%s,"%s watts");}'
                         % (key, key, number(watts), label, key))
    if "dir" in expect:
        lines.append('check(energy_grid_direction(d.grid)==ENERGY_DIR_%s,%s,"grid direction");'
                     % (DIRS[expect["dir"]], label))
    lines.append("}")
    return "\n".join(lines)


def fixture_expect(f):
    e = f["expect"]
    out = {k: (e[k]["state"], e[k]["value_w"]) for k in ("pv", "grid", "house")}
    out["dir"] = e["flow"]["grid"]
    return out


class EnergyPresenterTests(unittest.TestCase):
    def run_c(self, blocks):
        source = """
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "energy_presenter.h"
static void check(int ok,const char *name,const char *field) {
    if (!ok) { fprintf(stderr,"%s: %s\\n",name,field); exit(1); }
}
int main(void) {
""" + "\n".join(blocks) + "\nreturn 0;\n}\n"
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "presenter_runner.c"
            exe = Path(tmp) / ("presenter_runner.exe" if os.name == "nt" else "presenter_runner")
            src.write_text(source, encoding="utf-8")
            cmd = shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(INCLUDE), str(src), "-lm", "-o", str(exe)]
            subprocess.run(cmd, check=True)
            subprocess.run([str(exe)], check=True)

    def test_shared_fixtures_on_screen(self):
        blocks = []
        for p in sorted(FIXTURES.glob("*.json")):
            f = json.loads(p.read_text(encoding="utf-8"))
            cfg = f["config"]
            # The device uses the decided v1 defaults and an unverified AC
            # boundary; only fixtures that match that config apply directly.
            if (cfg["stale_after_s"], cfg["max_skew_s"], cfg["battery"]) != (30, 5, "absent"):
                continue
            expect = fixture_expect(f)
            snap = f["snapshot"]
            house = ((snap or {}).get("measurements") or {}).get("house_power")
            if (snap is not None and not snapshot_errors(snap) and
                    (house is None or house.get("quality") == "unavailable")):
                # Missing house power is not derived on the device until the
                # common AC boundary is verified, so it stays missing.
                expect["house"] = ("missing", None)
            blocks.append(block(f["name"], f["snapshot"], timestamp(f["now"]), expect))
        self.assertGreaterEqual(len(blocks), 15, "too few fixtures apply to device defaults")
        self.run_c(blocks)

    def import_fixture(self):
        f = json.loads((FIXTURES / "01_import.json").read_text(encoding="utf-8"))
        self.assertEqual(f["expect"]["flow"]["grid"], "import")
        return f

    def test_readings_turn_stale_when_updates_stop(self):
        f = self.import_fixture()
        now = float(timestamp(f["now"]))
        sampled = max(float(timestamp(m["sampled_at"])) for m in f["snapshot"]["measurements"].values())
        fresh = fixture_expect(f)
        later = sampled + 30.5
        stale = {k: ("stale", None) for k in ("pv", "grid", "house")}
        stale["dir"] = "unknown"
        self.run_c([block("fresh", f["snapshot"], repr(now), fresh),
                    block("aged past stale_after_s", f["snapshot"], repr(later), stale)])

    def test_unsynchronized_clock_fails_closed(self):
        f = self.import_fixture()
        invalid = {k: ("invalid", None) for k in ("pv", "grid", "house")}
        invalid["dir"] = "unknown"
        missing = {k: ("missing", None) for k in ("pv", "grid", "house")}
        missing["dir"] = "unknown"
        self.run_c([
            block("clock not set", f["snapshot"], "energy_presenter_clock(1000.0)", invalid),
            block("clock NAN", f["snapshot"], "NAN", invalid),
            block("boot without producer", None, "NAN", missing),
            'check(isnan(energy_presenter_clock(1735689599.0)),"clock","before 2025");',
            'check(energy_presenter_clock(1764849600.0)==1764849600.0,"clock","synced");',
        ])


if __name__ == "__main__":
    unittest.main()
