"""Stable diagnostic ID catalog validator (#56)."""
import copy
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools"))
import check_diagnostic_ids as ids  # noqa: E402

HEADER = ("typedef enum { HMI_DIAG_SYSTEM=1,HMI_DIAG_CONFIGURATION,HMI_DIAG_GRAPHICS,HMI_DIAG_COMMUNICATION,"
          "HMI_DIAG_REGISTRY } hmi_diag_source_t;\n"
          "enum { HMI_DIAG_ERR_BOOT=1,HMI_DIAG_ERR_TASK=4 };\n")
CATALOG = {
    "version": 1,
    "groups": {"01": "System Manager", "03": "Graphics"},
    "legacy_sources": {"SYSTEM": "01", "GRAPHICS": "03"},
    "entries": [
        {"id": "0x010001", "name": "SYS_BEGIN", "kind": "checkpoint", "status": "ACTIVE", "owner": "System Manager",
         "description": "d", "context": []},
        {"id": "0x018001", "name": "SYS_TASK", "kind": "dtc", "status": "ACTIVE", "owner": "System Manager",
         "severity": "ERROR", "description": "d", "context": []},
        {"id": "0x038001", "name": "GFX_FAIL", "kind": "dtc", "status": "ACTIVE", "owner": "Graphics",
         "severity": "CRITICAL", "description": "d", "context": [{"name": "status", "type": "i32"}]},
    ],
    "legacy": [{"source": "SYSTEM", "code": 4, "id": "0x018001"}, {"source": "GRAPHICS", "code": 1, "id": "0x038001"}],
}


def run(mutate=None, previous=None):
    c = copy.deepcopy(CATALOG)
    if mutate:
        mutate(c)
    return ids.check(c, HEADER, previous)


def has(errors, text):
    return any(text in e for e in errors)


class CatalogRules(unittest.TestCase):
    def test_valid_catalog(self):
        self.assertEqual(run(), [])

    def test_id_format_group_and_zero(self):
        self.assertTrue(has(run(lambda c: c["entries"][0].update(id="0x10001")), "6 upper-case hex"))
        self.assertTrue(has(run(lambda c: c["entries"][0].update(id="0x010001"[:2] + "0a0001")), "6 upper-case hex"))
        self.assertTrue(has(run(lambda c: c["entries"][0].update(id="0x090001")), "not an approved group"))
        self.assertTrue(has(run(lambda c: c["entries"][0].update(id="0x010000")), "local code 0"))
        self.assertTrue(has(run(lambda c: c["entries"][0].update(id="0x000001")), "not an approved group"))
        self.assertTrue(has(run(lambda c: c["entries"][0].update(id=5)), "6 upper-case hex"))

    def test_kind_follows_the_dtc_bit(self):
        self.assertTrue(has(run(lambda c: c["entries"][0].update(id="0x018002")), "bit 15"))   # checkpoint with DTC bit
        self.assertTrue(has(run(lambda c: c["entries"][1].update(id="0x010002")), "bit 15"))   # DTC without it

    def test_owner_must_match_group(self):
        self.assertTrue(has(run(lambda c: c["entries"][0].update(owner="Graphics")), "does not match group"))

    def test_duplicate_id_and_name(self):
        self.assertTrue(has(run(lambda c: c["entries"][1].update(id="0x010001", owner="System Manager")), "duplicate id"))
        self.assertTrue(has(run(lambda c: c["entries"][1].update(name="SYS_BEGIN")), "duplicate name"))
        self.assertTrue(has(run(lambda c: c["entries"][0].update(name="bad name")), "invalid name"))

    def test_kind_status_description_severity(self):
        self.assertTrue(has(run(lambda c: c["entries"][0].update(kind="event")), "kind must be"))
        self.assertTrue(has(run(lambda c: c["entries"][0].update(status="NEW")), "status must be"))
        self.assertTrue(has(run(lambda c: c["entries"][0].update(description=" ")), "description is required"))
        self.assertTrue(has(run(lambda c: c["entries"][1].pop("severity")), "needs severity"))
        self.assertTrue(has(run(lambda c: c["entries"][1].update(severity="FATAL")), "needs severity"))
        self.assertTrue(has(run(lambda c: c["entries"][0].update(severity="INFO")), "no severity"))

    def test_context_schema(self):
        self.assertTrue(has(run(lambda c: c["entries"][0].update(context="x")), "must be a list"))
        self.assertTrue(has(run(lambda c: c["entries"][0].update(context=[{"name": "a", "type": "f32"}])), "unknown type"))
        self.assertTrue(has(run(lambda c: c["entries"][0].update(context=[{"name": "A", "type": "u8"}])), "invalid or duplicate"))
        self.assertTrue(has(run(lambda c: c["entries"][0].update(
            context=[{"name": "a", "type": "u8"}, {"name": "a", "type": "u8"}])), "invalid or duplicate"))
        five = [{"name": f"f{i}", "type": "u8"} for i in range(5)]
        self.assertTrue(has(run(lambda c: c["entries"][0].update(context=five)), "more than 4"))
        wide = [{"name": f"f{i}", "type": "u32"} for i in range(4)]
        self.assertTrue(has(run(lambda c: c["entries"][0].update(context=wide)), "limit 12"))
        ok = [{"name": f"f{i}", "type": "u32"} for i in range(3)]
        self.assertEqual(run(lambda c: c["entries"][0].update(context=ok)), [])

    def test_version(self):
        self.assertTrue(has(run(lambda c: c.update(version=2)), "unsupported"))
        self.assertTrue(has(run(lambda c: c["groups"].update({"00": "x", "ZZ": "y"})), "invalid group"))


class LegacyMapping(unittest.TestCase):
    def test_target_rules(self):
        self.assertTrue(has(run(lambda c: c["legacy"][0].update(id="0x999999")), "not in the catalog"))
        self.assertTrue(has(run(lambda c: c["legacy"][0].update(id="0x010001")), "not a DTC"))
        self.assertTrue(has(run(lambda c: c["legacy"][0].update(id="0x038001")), "not in group 01"))
        self.assertTrue(has(run(lambda c: c["legacy"][0].update(source="BOGUS")), "unknown legacy source"))

    def test_pair_rules(self):
        self.assertTrue(has(run(lambda c: c["legacy"].append(dict(c["legacy"][0]))), "duplicate mapping"))
        self.assertTrue(has(run(lambda c: c["legacy"][0].update(code=0)), "positive integer"))
        self.assertTrue(has(run(lambda c: c["legacy"][0].update(code=True)), "positive integer"))
        self.assertTrue(has(run(lambda c: c["legacy"].append(
            {"source": "SYSTEM", "code": 1, "id": "0x018001"})), "more than one pair"))

    def test_header_traceability(self):
        self.assertTrue(has(run(lambda c: c["legacy"][0].update(code=9)), "code is not in the diagnostics header"))
        c = copy.deepcopy(CATALOG)
        c["legacy_sources"]["REGISTRY"] = "04"
        c["groups"]["04"] = "GMR"
        c["entries"].append({"id": "0x048001", "name": "GMR_X", "kind": "dtc", "status": "ACTIVE", "owner": "GMR",
                             "severity": "ERROR", "description": "d", "context": []})
        c["legacy"].append({"source": "REGISTRY", "code": 1, "id": "0x048001"})
        self.assertEqual(ids.check(c, HEADER), [])
        self.assertTrue(has(ids.check(c, "enum { HMI_DIAG_ERR_BOOT=1,HMI_DIAG_ERR_TASK=4 };"), "source is not in the diagnostics header"))
        self.assertEqual(ids.header_legacy(""), (set(), {}))


class Immutability(unittest.TestCase):
    def test_unchanged_and_added(self):
        self.assertEqual(run(previous=copy.deepcopy(CATALOG)), [])
        newer = copy.deepcopy(CATALOG)
        newer["entries"].append({"id": "0x010002", "name": "SYS_NEXT", "kind": "checkpoint", "status": "ACTIVE",
                                 "owner": "System Manager", "description": "d", "context": []})
        self.assertEqual(ids.check(newer, HEADER, CATALOG), [])

    def test_removal_and_change_rejected(self):
        self.assertTrue(has(run(lambda c: c["entries"].pop(0), CATALOG), "removed"))
        self.assertTrue(has(run(lambda c: c["entries"][1].update(name="SYS_OTHER"), CATALOG), "name changed"))
        self.assertTrue(has(run(lambda c: c["entries"][2].update(context=[]), CATALOG), "context changed"))
        swapped = lambda c: c["entries"][0].update(kind="dtc", severity="INFO")  # noqa: E731
        self.assertTrue(has(run(swapped, CATALOG), "kind changed"))

    def test_retired_stays_reserved_and_names_not_reused(self):
        retired = copy.deepcopy(CATALOG)
        retired["entries"][0]["status"] = "RETIRED"
        self.assertEqual(ids.check(retired, HEADER, CATALOG), [])
        self.assertTrue(has(run(lambda c: c["entries"][0].update(status="ACTIVE"), retired), "cannot be revived"))
        reuse = copy.deepcopy(CATALOG)
        reuse["entries"].pop(0)
        reuse["entries"].append({"id": "0x010009", "name": "SYS_BEGIN", "kind": "checkpoint", "status": "ACTIVE",
                                 "owner": "System Manager", "description": "d", "context": []})
        errs = ids.check(reuse, HEADER, CATALOG)
        self.assertTrue(has(errs, "removed") and has(errs, "already used by 0x010001"))


class CommandLine(unittest.TestCase):
    def run_cli(self, *args):
        return subprocess.run([sys.executable, str(ROOT / "tools" / "check_diagnostic_ids.py"), *args],
                              capture_output=True, text=True)

    def test_repository_catalog_is_valid(self):
        proc = self.run_cli()
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("catalog ok", proc.stdout)

    def test_repository_catalog_is_valid_against_itself_as_previous(self):
        path = ids.CATALOG
        self.assertEqual(self.run_cli("--previous", str(path)).returncode, 0)

    def test_missing_and_invalid_input(self):
        self.assertEqual(self.run_cli("--catalog", "/nonexistent.json").returncode, 2)
        with tempfile.TemporaryDirectory() as d:
            bad = Path(d) / "bad.json"
            bad.write_text("{", encoding="utf-8")
            self.assertEqual(self.run_cli("--catalog", str(bad)).returncode, 2)
            broken = copy.deepcopy(CATALOG)
            broken["entries"][0]["id"] = "0x000000"
            f = Path(d) / "c.json"
            f.write_text(json.dumps(broken), encoding="utf-8")
            proc = self.run_cli("--catalog", str(f))
            self.assertEqual(proc.returncode, 1)
            self.assertIn("ERROR", proc.stderr)


if __name__ == "__main__":
    unittest.main()
