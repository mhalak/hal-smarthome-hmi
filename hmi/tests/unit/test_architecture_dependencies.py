"""Architecture dependency enforcement (#75): actual CMake requirements and project include edges are checked
against the approved V4 rules (hmi/firmware/architecture/rules.json); existing transitional edges are baselined.

The tests build tiny synthetic component trees (positive and negative fixtures) and also run the checker on the
real tree. No hardware, no firmware build."""
import json
import subprocess
import sys
import tempfile
import textwrap
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools"))
import check_architecture as ca  # noqa: E402

RULES = {
    "version": 1,
    "groups": {"graphics": ["lvgl__lvgl", "espressif__esp_lvgl_adapter"], "transport_drivers": ["esp_wifi", "mqtt", "esp_driver_uart"]},
    "vendor_headers": [
        {"pattern": "^lvgl(/.*)?\\.h$|^lvgl\\.h$", "component": "lvgl__lvgl"},
        {"pattern": "^esp_lv_adapter\\.h$", "component": "espressif__esp_lvgl_adapter"},
        {"pattern": "^esp_wifi\\.h$", "component": "esp_wifi"},
    ],
    "forbidden": [
        {"from": "gmr", "to": ["communication", "application", "bsp", "group:graphics", "group:transport_drivers"], "reason": "GMR is independent of transport, GUI and BSP", "ref": "V4 dependency rules"},
        {"from": "application", "to": ["communication", "bsp", "group:transport_drivers"], "reason": "applications use GMR and platform services only", "ref": "V4 dependency rules"},
        {"from": "communication", "to": ["application", "bsp", "group:graphics"], "reason": "transport code is independent of GUI", "ref": "V4 dependency rules"},
    ],
    "composition_roots": ["system_manager"],
}


def write(path: Path, text: str = "") -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(textwrap.dedent(text).lstrip("\n"), encoding="utf-8")


def component(root: Path, name: str, requires=(), priv_requires=(), include_dirs=("include",), priv_include_dirs=(), sources=None, files=None):
    """A component with `src/<name>.c` plus the given extra files {relative path: text}."""
    base = root / name
    sources = sources if sources is not None else [f"src/{name}.c"]
    parts = ["idf_component_register(", "    SRCS " + " ".join(f'"{s}"' for s in sources),
             "    INCLUDE_DIRS " + " ".join(f'"{d}"' for d in include_dirs)]
    if priv_include_dirs:
        parts.append("    PRIV_INCLUDE_DIRS " + " ".join(f'"{d}"' for d in priv_include_dirs))
    if requires:
        parts.append("    REQUIRES " + " ".join(requires))
    if priv_requires:
        parts.append("    PRIV_REQUIRES " + " ".join(priv_requires))
    parts.append(")")
    write(base / "CMakeLists.txt", "\n".join(parts) + "\n")
    for rel, text in (files or {}).items():
        write(base / rel, text)
    if f"src/{name}.c" in sources and not (files and f"src/{name}.c" in files):
        write(base / f"src/{name}.c", "/* empty */\n")


def run(components: Path, baseline=None, rules=None):
    return ca.check(components, rules or RULES, baseline or {"entries": []})


def only(*names):
    """The rules restricted to rules whose source component exists in a small fixture tree."""
    r = json.loads(json.dumps(RULES))
    r["forbidden"] = [x for x in r["forbidden"] if x["from"] in names]
    return r


def kinds(result):
    return sorted((v.kind, v.source, v.target) for v in result.new)


class CheckerTests(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.root = Path(self._tmp.name)

    def clean_tree(self):
        component(self.root, "gmr", files={"include/gmr.h": "/* gmr */\n"})
        component(self.root, "communication", requires=["gmr"], files={"include/comm.h": "/* c */\n", "src/priv.h": "/* p */\n",
                  "src/communication.c": '#include "gmr.h"\n#include "priv.h"\n#include <stdio.h>\n'})
        component(self.root, "application", priv_requires=["gmr", "lvgl__lvgl"], files={"src/application.c": '#include "gmr.h"\n#include "lvgl.h"\n'})

    # --- positive -------------------------------------------------------------------------------------
    def test_relative_include_resolves_from_including_file_even_with_local_shadow(self):
        self.clean_tree()
        write(self.root / "application/src/priv.h", "/* unrelated */")
        write(self.root / "application/src/application.c",
              '#include "../../communication/src/priv.h"')
        self.assertEqual(kinds(run(self.root)), [
            ("forbidden-include", "application", "communication"),
            ("private-header", "application", "communication"),
            ("undeclared-dependency", "application", "communication"),
        ])

    def test_clean_tree_has_no_violations(self):
        self.clean_tree()
        result = run(self.root)
        self.assertEqual(kinds(result), [])
        self.assertEqual(result.stale, [])
        self.assertEqual(result.components, ["application", "communication", "gmr"])

    def test_composition_root_may_depend_on_everything(self):
        self.clean_tree()
        component(self.root, "system_manager", priv_requires=["application", "communication", "gmr", "espressif__esp_lvgl_adapter"],
                  files={"src/system_manager.c": '#include "gmr.h"\n#include "comm.h"\n#include "esp_lv_adapter.h"\n'})
        self.assertEqual(kinds(run(self.root)), [])

    def test_public_requires_propagate_for_includes(self):
        component(self.root, "gmr", files={"include/gmr.h": "/* g */\n"})
        component(self.root, "mid", requires=["gmr"], files={"include/mid.h": "/* m */\n"})
        component(self.root, "top", priv_requires=["mid"], files={"src/top.c": '#include "mid.h"\n#include "gmr.h"\n'})
        self.assertEqual(kinds(run(self.root, rules=only("gmr"))), [])           # gmr reaches top through mid's public REQUIRES

    # --- negative -------------------------------------------------------------------------------------
    def test_forbidden_cmake_requirement(self):
        self.clean_tree()
        write(self.root / "gmr" / "CMakeLists.txt", 'idf_component_register(SRCS "src/gmr.c" INCLUDE_DIRS "include" PRIV_REQUIRES communication)\n')
        self.assertIn(("forbidden-require", "gmr", "communication"), kinds(run(self.root)))

    def test_forbidden_requirement_through_a_group(self):
        self.clean_tree()
        write(self.root / "gmr" / "CMakeLists.txt", 'idf_component_register(SRCS "src/gmr.c" INCLUDE_DIRS "include" PRIV_REQUIRES lvgl__lvgl)\n')
        self.assertIn(("forbidden-require", "gmr", "lvgl__lvgl"), kinds(run(self.root)))

    def test_forbidden_include_of_a_project_component(self):
        self.clean_tree()
        write(self.root / "gmr" / "src" / "gmr.c", '#include "comm.h"\n')
        found = kinds(run(self.root))
        self.assertIn(("forbidden-include", "gmr", "communication"), found)

    def test_forbidden_include_of_a_vendor_header(self):
        self.clean_tree()
        write(self.root / "communication" / "src" / "communication.c", '#include "lvgl.h"\n#include <esp_wifi.h>\n')
        found = kinds(run(self.root))
        self.assertIn(("forbidden-include", "communication", "lvgl__lvgl"), found)
        self.assertNotIn(("forbidden-include", "communication", "esp_wifi"), found)    # communication may use its own drivers

    def test_forbidden_vendor_include_in_gmr(self):
        self.clean_tree()
        write(self.root / "gmr" / "src" / "gmr.c", "#include <esp_wifi.h>\n")
        self.assertIn(("forbidden-include", "gmr", "esp_wifi"), kinds(run(self.root)))

    def test_undeclared_dependency(self):
        self.clean_tree()
        write(self.root / "communication" / "CMakeLists.txt", 'idf_component_register(SRCS "src/communication.c" INCLUDE_DIRS "include")\n')
        self.assertIn(("undeclared-dependency", "communication", "gmr"), kinds(run(self.root)))

    def test_private_header_used_across_components(self):
        self.clean_tree()
        write(self.root / "application" / "src" / "application.c", '#include "gmr.h"\n#include "priv.h"\n')
        self.assertIn(("private-header", "application", "communication"), kinds(run(self.root)))

    def test_private_include_dir_is_not_public(self):
        component(self.root, "gmr", include_dirs=("include",), priv_include_dirs=("internal",), files={"internal/secret.h": "/* s */\n", "include/gmr.h": "/* g */\n"})
        component(self.root, "other", priv_requires=["gmr"], files={"src/other.c": '#include "secret.h"\n'})
        self.assertIn(("private-header", "other", "gmr"), kinds(run(self.root, rules=only("gmr"))))

    def test_scoped_exception_does_not_leak_to_other_components(self):
        self.clean_tree()
        component(self.root, "system_manager", priv_requires=["communication"], files={"src/system_manager.c": '#include "comm.h"\n'})
        write(self.root / "application" / "src" / "application.c", '#include "comm.h"\n')
        found = kinds(run(self.root))
        self.assertIn(("forbidden-include", "application", "communication"), found)
        self.assertFalse([k for k in found if k[1] == "system_manager"])

    def test_unknown_rule_target_is_rejected(self):
        self.clean_tree()
        bad = json.loads(json.dumps(RULES))
        bad["forbidden"][0]["to"].append("group:nonexistent")
        with self.assertRaises(ca.RuleError):
            run(self.root, rules=bad)

    def test_missing_component_in_rules_is_reported(self):
        self.clean_tree()
        bad = json.loads(json.dumps(RULES))
        bad["forbidden"].append({"from": "ghost", "to": ["gmr"], "reason": "x", "ref": "y"})
        with self.assertRaises(ca.RuleError):
            run(self.root, rules=bad)

    def test_dependency_variables_fail_closed(self):
        for keyword in ("REQUIRES", "PRIV_REQUIRES", "INCLUDE_DIRS", "PRIV_INCLUDE_DIRS"):
            with self.subTest(keyword=keyword):
                with self.assertRaises(ca.RuleError):
                    ca.parse_register('set(deps communication)\nidf_component_register(SRCS "a.c" '+keyword+' ${deps})')
        with self.assertRaises(ca.RuleError):
            ca.parse_register('idf_component_register(SRCS "a.c" REQUIRES "gmr;${deps}")')

    def test_literal_lists_and_source_variables(self):
        parsed=ca.parse_register('set(srcs "a.c")\nidf_component_register(SRCS ${srcs} REQUIRES "gmr;communication" INCLUDE_DIRS "include")')
        self.assertEqual(parsed["REQUIRES"], ["gmr", "communication"])

    def test_multiple_or_indirect_registers_fail_closed(self):
        for code in (
            'idf_component_register(SRCS "a.c")\nidf_component_register(SRCS "b.c")',
            'idf_component_register(SRCS "a.c"\n',
            'idf_component_register(SRCS "a.c")\ntarget_link_libraries(${COMPONENT_LIB} PRIVATE communication)',
            'idf_component_register(SRCS "a.c")\ntarget_include_directories(${COMPONENT_LIB} PRIVATE ../communication/include)',
            'idf_component_register(SRCS "a.c")\ninclude(deps.cmake)',
        ):
            with self.subTest(code=code), self.assertRaises(ca.RuleError):
                ca.parse_register(code)

    def test_repository_baseline_cannot_silently_grow(self):
        with self.assertRaises(ca.RuleError):
            ca.require_clean_repository_baseline({"entries":[{"id":"x","reason":"transitional"}]})
        ca.require_clean_repository_baseline({"entries":[]})

    # --- baseline -------------------------------------------------------------------------------------
    def test_baseline_accepts_only_the_listed_edge_and_requires_a_reason(self):
        self.clean_tree()
        write(self.root / "application" / "src" / "application.c", '#include "gmr.h"\n#include "comm.h"\n')
        first = run(self.root)
        self.assertEqual(sorted(v.kind for v in first.new), ["forbidden-include", "undeclared-dependency"])   # one include, two rules
        entries = [{"id": v.id, "reason": "transitional: documented in components/README.md"} for v in first.new]
        accepted = run(self.root, baseline={"entries": entries})
        self.assertEqual(accepted.new, [])
        self.assertEqual(sorted(v.id for v in accepted.baselined), sorted(e["id"] for e in entries))
        self.assertTrue(all(v.reason for v in accepted.baselined))
        with self.assertRaises(ca.RuleError):
            run(self.root, baseline={"entries": [{"id": entries[0]["id"], "reason": ""}]})
        # a second, different edge is still new, and so is the same edge from another file's detail
        write(self.root / "application" / "src" / "more.c", '#include "priv.h"\n')
        self.assertTrue(run(self.root, baseline={"entries": entries}).new)

    def test_stale_baseline_entry_fails(self):
        self.clean_tree()
        result = run(self.root, baseline={"entries": [{"id": "forbidden-include|application|communication|comm.h", "reason": "old"}]})
        self.assertEqual(result.stale, ["forbidden-include|application|communication|comm.h"])
        self.assertFalse(result.ok)

    def test_duplicate_baseline_entries_are_rejected(self):
        self.clean_tree()
        e = {"id": "x|y|z|w", "reason": "r"}
        with self.assertRaises(ca.RuleError):
            run(self.root, baseline={"entries": [e, dict(e)]})

    def test_cli_exit_codes(self):
        self.clean_tree()
        rules, baseline = self.root / "rules.json", self.root / "baseline.json"
        rules.write_text(json.dumps(RULES), encoding="utf-8")
        baseline.write_text(json.dumps({"entries": []}), encoding="utf-8")
        cmd = [sys.executable, str(ROOT / "tools" / "check_architecture.py"), "--components", str(self.root), "--rules", str(rules), "--baseline", str(baseline)]
        self.assertEqual(subprocess.run(cmd, capture_output=True, text=True).returncode, 0)
        write(self.root / "gmr" / "src" / "gmr.c", '#include "comm.h"\n')
        bad = subprocess.run(cmd, capture_output=True, text=True)
        self.assertEqual(bad.returncode, 1)
        self.assertIn("forbidden-include", bad.stdout + bad.stderr)


class RealTreeTests(unittest.TestCase):
    def test_real_tree_matches_rules_and_baseline(self):
        proc = subprocess.run([sys.executable, str(ROOT / "tools" / "check_architecture.py")], capture_output=True, text=True, cwd=ROOT)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)

    def test_real_tree_rejects_a_new_forbidden_edge_and_a_new_undeclared_one(self):
        import shutil
        rules = json.loads((ROOT / "hmi" / "firmware" / "architecture" / "rules.json").read_text(encoding="utf-8"))
        baseline = json.loads((ROOT / "hmi" / "firmware" / "architecture" / "baseline.json").read_text(encoding="utf-8"))
        with tempfile.TemporaryDirectory() as tmp:
            comps, main = Path(tmp) / "components", Path(tmp) / "main"
            shutil.copytree(ROOT / "hmi" / "firmware" / "components", comps)
            shutil.copytree(ROOT / "hmi" / "firmware" / "main", main)
            self.assertTrue(ca.check(comps, rules, baseline, [main]).ok)             # the copy is as clean as the tree
            target = next((comps / "application").rglob("energy_live.c"))
            target.write_text('#include "comm_service.h"\n#include "waveshare_rgb_lcd_port.h"\n' + target.read_text(encoding="utf-8"), encoding="utf-8")
            found = {(v.kind, v.source, v.target) for v in ca.check(comps, rules, baseline, [main]).new}
            self.assertIn(("forbidden-include", "application", "communication"), found)
            self.assertIn(("forbidden-include", "application", "bsp"), found)
            self.assertIn(("undeclared-dependency", "application", "communication"), found)
            target.write_text(target.read_text(encoding="utf-8").split("\n", 2)[2], encoding="utf-8")
            gmr_src = comps / "gmr" / "src" / "gmr.cpp"
            gmr_src.write_text('#include "lvgl.h"\n' + gmr_src.read_text(encoding="utf-8"), encoding="utf-8")
            self.assertIn(("forbidden-include", "gmr", "lvgl__lvgl"), {(v.kind, v.source, v.target) for v in ca.check(comps, rules, baseline, [main]).new})

    def test_rules_cover_every_v4_boundary_in_the_issue(self):
        rules = json.loads((ROOT / "hmi" / "firmware" / "architecture" / "rules.json").read_text(encoding="utf-8"))
        pairs = {(r["from"], t) for r in rules["forbidden"] for t in r["to"]}
        for needed in [("gmr", "communication"), ("gmr", "group:graphics"), ("gmr", "bsp"), ("application", "communication"),
                       ("application", "bsp"), ("communication", "group:graphics"), ("communication", "application")]:
            self.assertIn(needed, pairs)
        for r in rules["forbidden"]:
            self.assertTrue(r["reason"] and r["ref"])


if __name__ == "__main__":
    unittest.main()
