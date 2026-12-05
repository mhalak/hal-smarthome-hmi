import copy
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools"))
import check_interface_catalog as cat  # noqa: E402

DOC = "| ID / provider | a | b | State |\n| --- | --- | --- | --- |\n| I-ONE / one | x | y | PARTIAL |\n| I-TWO | x | y | PROPOSED |\n"
CATALOG = {
    "unclaimed_public_headers": [{"header": "one/include/types.h", "reason": "shared types"}],
    "interfaces": [
        {"id": "I-ONE", "status": "PARTIAL", "owner": "o", "issue": "#1", "headers": ["one/include/one.h"],
         "operations": [{"name": "one_open", "state": "IMPLEMENTED"}, {"name": "one_close", "state": "PLANNED"}],
         "tests": ["t.py"]},
        {"id": "I-TWO", "status": "PROPOSED", "owner": "o", "issue": "#1", "headers": [],
         "operations": [{"name": "two_report", "state": "PLANNED"}], "tests": []},
    ],
}


class CatalogFixture(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.repo = Path(self.tmp.name)
        self.comps = self.repo / "components"
        (self.comps / "one" / "include").mkdir(parents=True)
        (self.comps / "one" / "CMakeLists.txt").write_text('idf_component_register(SRCS "one.c" INCLUDE_DIRS "include")\n')
        (self.comps / "one" / "include" / "one.h").write_text("int one_open(void);\n")
        (self.comps / "one" / "include" / "types.h").write_text("typedef int t;\n")
        (self.comps / "one" / "one.c").write_text('#include "one.h"\nint one_open(void){return 0;}\n')
        (self.repo / "t.py").write_text("")

    def run_check(self, catalog=None, doc=DOC):
        return cat.check(catalog or copy.deepcopy(CATALOG), doc, self.comps, [], self.repo)

    def mutated(self, fn):
        c = copy.deepcopy(CATALOG)
        fn(c)
        return c


class CatalogChecks(CatalogFixture):
    def test_consistent_catalog_passes(self):
        self.assertEqual(self.run_check(), [])

    def test_missing_header_and_test(self):
        c = self.mutated(lambda c: c["interfaces"][0].update(headers=["one/include/gone.h"], tests=["nope.py"]))
        text = "\n".join(self.run_check(c))
        self.assertIn("header does not exist: one/include/gone.h", text)
        self.assertIn("test does not exist: nope.py", text)

    def test_implemented_operation_must_be_declared(self):
        c = self.mutated(lambda c: c["interfaces"][0]["operations"].append({"name": "one_ghost", "state": "IMPLEMENTED"}))
        self.assertIn("implemented operation one_ghost is not declared", "\n".join(self.run_check(c)))

    def test_planned_operation_must_not_exist(self):
        c = self.mutated(lambda c: c["interfaces"][0]["operations"].append({"name": "one_open", "state": "PLANNED"}))
        self.assertIn("planned operation one_open already appears", "\n".join(self.run_check(c)))

    def test_planned_operation_found_in_a_source_file_is_caught(self):
        (self.comps / "one" / "one.c").write_text('int two_report(void){return 1;}\n')
        self.assertIn("planned operation two_report already appears", "\n".join(self.run_check()))

    def test_proposed_interface_cannot_have_headers_or_implemented_operations(self):
        c = self.mutated(lambda c: c["interfaces"][1].update(headers=["one/include/one.h"]))
        self.assertIn("PROPOSED interface must not have headers", "\n".join(self.run_check(c)))
        c = self.mutated(lambda c: c["interfaces"][1]["operations"].append({"name": "one_open", "state": "IMPLEMENTED"}))
        self.assertIn("PROPOSED interface must not have headers", "\n".join(self.run_check(c)))

    def test_implemented_interface_rules(self):
        def f(c):
            c["interfaces"][0]["status"] = "IMPLEMENTED"
        errors = "\n".join(self.run_check(self.mutated(f), DOC.replace("PARTIAL", "IMPLEMENTED")))
        self.assertIn("has PLANNED operations", errors)
        def g(c):
            f(c)
            c["interfaces"][0]["operations"].pop()
            c["interfaces"][0]["tests"] = []
        errors = "\n".join(self.run_check(self.mutated(g), DOC.replace("PARTIAL", "IMPLEMENTED")))
        self.assertIn("needs at least one test", errors)

    def test_external_interface_needs_no_test(self):
        def f(c):
            c["interfaces"].append({"id": "I-EXT", "status": "IMPLEMENTED", "owner": "external", "issue": "#1",
                                    "headers": [], "operations": [], "tests": []})
        doc = DOC + "| I-EXT | v | v | IMPLEMENTED external API |\n"
        self.assertEqual(self.run_check(self.mutated(f), doc), [])

    def test_document_and_catalog_must_agree(self):
        self.assertIn("document state 'PROPOSED' does not start with catalog status PARTIAL",
                      "\n".join(self.run_check(doc=DOC.replace("PARTIAL", "PROPOSED"))))
        self.assertIn("I-TWO: missing from the document inventory",
                      "\n".join(self.run_check(doc=DOC.replace("| I-TWO | x | y | PROPOSED |\n", ""))))
        self.assertIn("I-THREE: in the document inventory but not in the catalog",
                      "\n".join(self.run_check(doc=DOC + "| I-THREE | x | y | PARTIAL |\n")))

    def test_status_prefix_is_not_a_substring_match(self):
        self.assertIn("does not start with", "\n".join(self.run_check(doc=DOC.replace("PARTIAL", "PARTIALLY"))))

    def test_owner_issue_and_status_are_validated(self):
        c = self.mutated(lambda c: c["interfaces"][0].update(owner=" ", status="DONE"))
        self.assertIn("unknown status 'DONE'", "\n".join(self.run_check(c)))
        c = self.mutated(lambda c: c["interfaces"][0].update(owner=" "))
        self.assertIn("owner and issue are required", "\n".join(self.run_check(c)))

    def test_duplicate_id(self):
        c = self.mutated(lambda c: c["interfaces"].append(copy.deepcopy(c["interfaces"][1])))
        self.assertIn("duplicate interface id I-TWO", "\n".join(self.run_check(c)))


class PublicHeaderCoverage(CatalogFixture):
    def test_new_public_header_must_be_catalogued(self):
        (self.comps / "one" / "include" / "extra.h").write_text("int extra(void);\n")
        self.assertIn("public header one/include/extra.h is not in the interface catalog", "\n".join(self.run_check()))

    def test_private_header_needs_no_entry(self):
        (self.comps / "one" / "private.h").write_text("int hidden(void);\n")
        self.assertEqual(self.run_check(), [])

    def test_unclaimed_entries_need_reason_and_must_not_be_stale_or_claimed(self):
        c = self.mutated(lambda c: c["unclaimed_public_headers"][0].update(reason=""))
        self.assertIn("unclaimed header needs a reason", "\n".join(self.run_check(c)))
        c = self.mutated(lambda c: c["unclaimed_public_headers"].append({"header": "one/include/gone.h", "reason": "x"}))
        self.assertIn("entry is stale", "\n".join(self.run_check(c)))
        c = self.mutated(lambda c: c["unclaimed_public_headers"].append({"header": "one/include/one.h", "reason": "x"}))
        self.assertIn("both claimed and listed as unclaimed", "\n".join(self.run_check(c)))


class RealCatalog(unittest.TestCase):
    def test_checked_in_catalog_is_consistent(self):
        proc = subprocess.run([sys.executable, str(ROOT / "tools" / "check_interface_catalog.py")], capture_output=True, text=True)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)

    def test_missing_catalog_is_a_configuration_error(self):
        proc = subprocess.run([sys.executable, str(ROOT / "tools" / "check_interface_catalog.py"), "--catalog", "/nonexistent.json"],
                              capture_output=True, text=True)
        self.assertEqual(proc.returncode, 2)

    def test_placeholders_are_not_marked_implemented(self):
        data = json.loads((ROOT / "hmi/firmware/architecture/interfaces.json").read_text())
        for i in data["interfaces"]:
            if i["id"] == "I-HISTORY":
                self.assertEqual(i["status"], "PROPOSED")
                self.assertEqual(i["headers"], [])
            elif i["id"] == "I-DIAG":
                self.assertEqual(i["status"], "PARTIAL")
                self.assertIn("platform_services/diagnostics/include/diagnostics_manager.h", i["headers"])
                self.assertIn("hmi/tests/unit/test_diagnostics_manager.py", i["tests"])


if __name__ == "__main__":
    unittest.main()
