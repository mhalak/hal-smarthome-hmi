"""tools/export_public.py (#116): builds the public tree from a clean checkout, excludes the private site profile and
fails on any private content. Every test builds a throw-away git repository; nothing here is real site data."""
import importlib.util
import json
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location("export_public", ROOT / "tools/export_public.py")
export_public = importlib.util.module_from_spec(spec)
spec.loader.exec_module(export_public)

ZONES = {"ground": {"label": "G", "svg": "ground.svg", "zones": [{"id": "ground.zebra_room", "name": "Zebra lounge", "short": "Zeb"},
                                                                  {"id": "ground.hall", "name": "Hall"}]},
         "first": {"label": "F", "svg": "first.svg", "zones": [{"id": "first.attic", "name": "Attic"}]}}
DASH = "    demo: false\n    zones:\n      ground.zebra_room: {source: live, entity: climate.quokka_thermostat}\n"


class Repo:
    def __init__(self, tmp):
        self.root = Path(tmp) / "repo"
        self.root.mkdir()
        self.git("init", "-q")
        self.git("config", "user.email", "t@example.invalid")
        self.git("config", "user.name", "t")

    def git(self, *a):
        subprocess.run(["git", *a], cwd=self.root, check=True, capture_output=True)

    def write(self, rel, content, mode="w"):
        p = self.root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        if "b" in mode:
            p.write_bytes(content)
        else:
            p.write_text(content, encoding="utf-8")
        return p

    def commit(self):
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "x")

    def with_site(self, artwork="data:image/jpeg;base64," + "QUJD" * 60):
        self.write("site/profile.json", json.dumps({"profile_version": 1, "name": "owner-home-xyz", "private": True}))
        self.write("site/floorplans/zones.json", json.dumps(ZONES))
        self.write("site/floorplans/ground.svg", "<svg>ground plan secret geometry 12345</svg>")
        self.write("site/overview/house.json", json.dumps({"image": artwork, "paths": {}, "height": 1152}))
        self.write("site/dashboards/climate-dashboard.yaml", DASH)
        return self

    def run(self, out=None, **kw):
        out = out or Path(self.root).parent / "out"
        return export_public.export(self.root, out, **kw), out


class ExportTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.r = Repo(self._tmp.name)

    def kinds(self, report, rule=None):
        return [f for f in report.findings if f.kind == "error" and (rule is None or f.rule == rule)]

    # ---- the tree
    def test_copies_tracked_files_byte_for_byte_and_keeps_the_executable_bit(self):
        self.r.write("README.md", "# Hello\n")
        self.r.write("bin/blob.bin", bytes(range(256)), "wb")
        run = self.r.write("tools/run.sh", "#!/bin/sh\n")
        run.chmod(0o755)
        self.r.commit()
        report, out = self.r.run()
        self.assertEqual(report.errors(), [])
        self.assertEqual((out / "README.md").read_text(), "# Hello\n")
        self.assertEqual((out / "bin/blob.bin").read_bytes(), bytes(range(256)))
        self.assertTrue(os.access(out / "tools/run.sh", os.X_OK))
        self.assertFalse((out / ".git").exists())

    def test_excludes_the_private_site_profile_and_ignores_it_in_the_export(self):
        self.r.write("README.md", "x\n")
        self.r.write(".gitignore", "dist/\n")
        self.r.with_site().commit()
        report, out = self.r.run()
        self.assertEqual(report.errors(), [])
        self.assertFalse((out / "site").exists())
        self.assertEqual((out / ".gitignore").read_text().splitlines()[-1], "/site/")
        self.assertIn("dist/", (out / ".gitignore").read_text())
        self.assertGreater(len(report.excluded), 3)

    def test_creates_a_gitignore_when_there_is_none(self):
        self.r.write("README.md", "x\n")
        self.r.with_site().commit()
        _, out = self.r.run()
        self.assertEqual((out / ".gitignore").read_text().strip().splitlines()[-1], "/site/")

    def test_refuses_a_dirty_tree_unless_allowed(self):
        self.r.write("README.md", "x\n")
        self.r.commit()
        self.r.write("README.md", "changed\n")
        with self.assertRaises(export_public.ExportError):
            self.r.run()
        report, _ = self.r.run(Path(self._tmp.name) / "out2", allow_dirty=True)
        self.assertEqual(report.errors(), [])

    def test_untracked_files_are_never_exported(self):
        self.r.write("README.md", "x\n")
        self.r.commit()
        self.r.write("scratch.txt", "untracked\n")
        report, out = self.r.run(allow_dirty=True)
        self.assertFalse((out / "scratch.txt").exists())

    def test_output_directory_must_be_new_or_empty(self):
        self.r.write("README.md", "x\n")
        self.r.commit()
        out = Path(self._tmp.name) / "out"
        out.mkdir()
        (out / "keep.txt").write_text("precious")
        with self.assertRaises(export_public.ExportError):
            self.r.run(out)
        self.assertEqual((out / "keep.txt").read_text(), "precious")

    def test_check_only_writes_nothing(self):
        self.r.write("README.md", "x\n")
        self.r.commit()
        report, out = self.r.run(check_only=True)
        self.assertFalse(out.exists())
        self.assertEqual(report.errors(), [])

    def test_tracked_symlinks_are_refused(self):
        self.r.write("README.md", "x\n")
        os.symlink("/etc/hostname", self.r.root / "link")
        self.r.commit()
        report, out = self.r.run()
        self.assertTrue(self.kinds(report, "symlink"))
        self.assertFalse((out / "link").exists())

    # ---- terms derived from the private profile
    def test_zone_ids_entity_ids_and_names_of_the_profile_are_forbidden(self):
        self.r.with_site()
        self.r.write("docs/a.md", "see ground.zebra_room for details\n")
        self.r.write("docs/b.md", "entity climate.quokka_thermostat is bound\n")
        self.r.write("docs/c.md", "the Zebra lounge is warm\n")
        self.r.write("docs/clean.md", "nothing private here, just a Hall and an Attic\n")
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        files = {f.file for f in self.kinds(report)}
        self.assertEqual(files, {"docs/a.md", "docs/b.md", "docs/c.md"})
        self.assertEqual({f.rule for f in self.kinds(report)}, {"profile zone id", "profile entity id", "profile zone name"})

    def test_short_and_common_names_are_not_used_as_terms(self):
        self.r.with_site()
        self.r.write("docs/clean.md", "Zeb and the Hall and the Attic\n")
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertEqual(self.kinds(report), [])

    def test_the_profile_name_is_forbidden(self):
        self.r.with_site()
        self.r.write("docs/a.md", "built for owner-home-xyz\n")
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertEqual([f.rule for f in self.kinds(report)], ["profile name"])

    def test_the_artwork_and_copies_of_profile_files_are_detected(self):
        art = "data:image/jpeg;base64," + "QUJD" * 60
        self.r.with_site(art)
        self.r.write("docs/leak.json", json.dumps({"image": art}))
        self.r.write("docs/plan.svg", (self.r.root / "site/floorplans/ground.svg").read_text())
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertEqual({(f.file, f.rule) for f in self.kinds(report)}, {("docs/leak.json", "profile artwork"), ("docs/plan.svg", "copy of a profile file")})

    def test_allow_list_suppresses_a_derived_term(self):
        self.r.with_site()
        self.r.write("site/export-allow.txt", "Zebra lounge\n# a comment\n")
        self.r.write("docs/c.md", "the Zebra lounge is warm\n")
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertEqual(self.kinds(report), [])

    # ---- owner-supplied terms
    def test_listed_terms_are_errors_and_warn_terms_are_warnings(self):
        self.r.with_site()
        self.r.write("site/export-forbidden.txt", "# private names\nwallaby\nwarn:github.com/example-owner\n")
        self.r.write("docs/a.md", "The Wallaby is here\n")
        self.r.write("docs/b.md", "see github.com/example-owner/repo\n")
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertEqual([(f.file, f.rule) for f in self.kinds(report)], [("docs/a.md", "listed term")])
        self.assertEqual([(f.file, f.rule) for f in report.findings if f.kind == "warning" and f.rule == "listed term"], [("docs/b.md", "listed term")])

    def test_findings_never_echo_the_private_text(self):
        self.r.with_site()
        self.r.write("site/export-forbidden.txt", "wallaby\n")
        self.r.write("docs/a.md", "wallaby ground.zebra_room Zebra lounge climate.quokka_thermostat owner-home-xyz\n")
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        text = export_public.format_report(report)
        for secret in ("wallaby", "zebra", "Zebra", "quokka", "owner-home-xyz"):
            self.assertNotIn(secret, text)
        self.assertGreaterEqual(len(self.kinds(report)), 4)

    def test_matching_is_by_whole_token_so_words_inside_other_words_pass(self):
        self.r.with_site()
        self.r.write("site/export-forbidden.txt", "wombat\n")
        self.r.write("docs/a.md", "activation motivation Wombatovic\n")
        self.r.write("docs/b.md", "climate.wombat_s_room is a hit\n")
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertEqual([f.file for f in self.kinds(report)], ["docs/b.md"])

    def test_terms_that_the_public_example_profile_uses_are_not_forbidden(self):
        self.r.with_site()
        example = {"ground": {"label": "G", "svg": "ground.svg", "zones": [{"id": "ground.hall", "name": "Hall"}, {"id": "ground.zebra_room", "name": "Zebra lounge"}]},
                   "first": {"label": "F", "svg": "first.svg", "zones": [{"id": "first.attic", "name": "Attic"}]}}
        self.r.write("examples/site/floorplans/zones.json", json.dumps(example))
        self.r.write("examples/site/dashboards/climate-dashboard.yaml", "# synthetic example\n" + DASH)
        self.r.write("docs/a.md", "ground.zebra_room and Zebra lounge and climate.quokka_thermostat are in the public example\n")
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertEqual(self.kinds(report), [])

    def test_generic_placeholder_hostnames_pass_but_real_looking_ones_fail(self):
        self.r.write("docs/a.md", "mqtt://broker.local:1883\n")
        self.r.write("docs/b.md", "mqtt://nas-attic.local\n")
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertEqual([f.file for f in self.kinds(report, "local hostname")], ["docs/b.md"])

    def test_the_scanners_own_test_file_may_hold_fake_secrets_but_not_profile_terms(self):
        self.r.with_site()
        self.r.write("hmi/tests/unit/test_export_public.py", 'x = "password = \\"hunter2hunter2\\"" # 192.168.1.20\n')
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertEqual(self.kinds(report), [])
        self.r.write("hmi/tests/unit/test_export_public.py", "ground.zebra_room\n")
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertEqual([f.rule for f in self.kinds(report)], ["profile zone id"])

    # ---- one-time identifier rename applied to the exported tree
    def test_rename_rewrites_text_contents_and_paths_in_every_case_variant(self):
        self.r.write("src/oldname_core/x.h", "#ifndef OLDNAME_X_H\nnamespace oldname { class OldNameCard; }\n")
        self.r.write("bin/blob.bin", b"oldname\x00\xff", "wb")
        self.r.write("README.md", "Unrelated text\n")
        self.r.commit()
        report, out = self.r.run(renames=[("oldname", "newname"), ("OldName", "NewName")])
        self.assertEqual(report.errors(), [])
        self.assertEqual((out / "src/newname_core/x.h").read_text(), "#ifndef NEWNAME_X_H\nnamespace newname { class NewNameCard; }\n")
        self.assertEqual((out / "bin/blob.bin").read_bytes(), b"oldname\x00\xff")
        self.assertFalse((out / "src/oldname_core").exists())
        self.assertIn("src/newname_core/x.h", report.included)

    def test_rename_refuses_a_path_collision_and_empty_names(self):
        self.r.write("a/oldname.txt", "1\n")
        self.r.write("a/newname.txt", "2\n")
        self.r.commit()
        with self.assertRaises(export_public.ExportError):
            self.r.run(renames=[("oldname", "newname")])
        with self.assertRaises(export_public.ExportError):
            self.r.run(renames=[("", "x")])

    def test_rename_does_not_hide_private_terms_from_the_scan(self):
        self.r.with_site()
        self.r.write("docs/a.md", "ground.zebra_room oldname\n")
        self.r.commit()
        report, out = self.r.run(renames=[("oldname", "newname")])
        self.assertTrue(self.kinds(report, "profile zone id"))
        self.assertFalse(out.exists() and any(out.iterdir()))

    # ---- generic scan, also for a public checkout without site/
    def test_generic_secret_patterns(self):
        key = "-----BEGIN " + "PRIVATE KEY-----"
        self.r.write("a.txt", key + "\n")
        self.r.write("b.py", 'password = "hunter2hunter2"\n')
        self.r.write("c.md", "broker at 192.168.1.20 and 10.0.0.7\n")
        self.r.write("d.md", "host gadget.local\n")
        self.r.write("e.md", "mail someone@gmail.com\n")
        self.r.write("ok.md", "token = \"<your-token>\" and noreply@anthropic.com and user@example.com\n")
        self.r.write("ok2.md", 'password = ""\nsecret: "placeholder"\n')
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertEqual({f.file for f in self.kinds(report)}, {"a.txt", "b.py", "c.md", "d.md", "e.md"})

    def test_binary_files_are_not_scanned_as_text_but_are_hash_checked(self):
        self.r.with_site()
        blob = b"\x00\x01binary plan \x00"
        self.r.write("site/floorplans/plan.bin", blob, "wb")
        self.r.write("docs/copy.bin", blob, "wb")
        self.r.write("docs/other.bin", b"\x00password = \"hunter2hunter2\"", "wb")
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertEqual([(f.file, f.rule) for f in self.kinds(report)], [("docs/copy.bin", "copy of a profile file")])

    def test_empty_placeholder_files_are_not_copies_of_profile_files(self):
        self.r.with_site()
        self.r.write("site/floorplans/.gitkeep", "")
        self.r.write("docs/.gitkeep", "")
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertEqual(self.kinds(report), [])

    def test_missing_licence_is_a_warning_only(self):
        self.r.write("README.md", "x\n")
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertEqual(report.errors(), [])
        self.assertIn("no LICENSE file", export_public.format_report(report))
        self.r.write("LICENSE", "MIT\n")
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertNotIn("no LICENSE file", export_public.format_report(report))

    def test_a_public_checkout_without_a_profile_still_runs_the_generic_scan(self):
        self.r.write("README.md", "ok\n")
        self.r.write("x.md", "ip 172.16.4.4\n")
        self.r.commit()
        report, _ = self.r.run(check_only=True)
        self.assertEqual([f.file for f in self.kinds(report)], ["x.md"])

    def test_a_failing_scan_does_not_leave_an_output_tree(self):
        self.r.write("x.md", "ip 172.16.4.4\n")
        self.r.commit()
        report, out = self.r.run()
        self.assertTrue(report.errors())
        self.assertFalse(out.exists())

    # ---- the real repository
    @unittest.skipUnless((ROOT / ".git").exists(), "needs a git checkout (not the exported tree)")
    def test_the_real_repository_has_a_working_export_rule_set(self):
        # No private data is needed: this only checks the tool runs on the checkout and excludes site/.
        report = export_public.export(ROOT, None, check_only=True, allow_dirty=True)
        self.assertTrue(all(not f.startswith("site/") for f in report.included))
        self.assertTrue(any(f.startswith("site/") for f in report.excluded) or not (ROOT / "site").exists())


if __name__ == "__main__":
    unittest.main()
