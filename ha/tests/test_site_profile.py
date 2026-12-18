"""Site profile (#116): resolution order, validation of a profile, and that the HA build is driven by it."""
import importlib.util
import json
import shutil
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def load(name, rel):
    spec = importlib.util.spec_from_file_location(name, ROOT / rel)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


site_profile = load("site_profile", "tools/site_profile.py")
build_ha = load("build_ha", "tools/build_ha.py")
EXAMPLE = ROOT / "examples/site"


class ResolveTest(unittest.TestCase):
    def test_order_explicit_env_site_example(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "examples/site").mkdir(parents=True)
            self.assertEqual(site_profile.resolve(root, env={}), root / "examples/site")
            (root / "site").mkdir()
            self.assertEqual(site_profile.resolve(root, env={}), root / "site")
            env = {"SMARTHOME_SITE_DIR": str(root / "envsite")}
            (root / "envsite").mkdir()
            self.assertEqual(site_profile.resolve(root, env=env), root / "envsite")
            (root / "explicit").mkdir()
            self.assertEqual(site_profile.resolve(root, site=root / "explicit", env=env), root / "explicit")

    def test_a_named_profile_must_exist(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with self.assertRaises(site_profile.ProfileError):
                site_profile.resolve(root, site=root / "missing", env={})
            with self.assertRaises(site_profile.ProfileError):
                site_profile.resolve(root, env={"SMARTHOME_SITE_DIR": str(root / "missing")})
            with self.assertRaises(site_profile.ProfileError):
                site_profile.resolve(root, env={})     # nothing at all, not even the example


class LoadTest(unittest.TestCase):
    def copy(self, tmp):
        dst = Path(tmp) / "profile"
        shutil.copytree(EXAMPLE, dst)
        return dst

    def test_example_profile_is_valid_and_not_private(self):
        p = site_profile.load(EXAMPLE)
        self.assertEqual(p.version, 1)
        self.assertFalse(p.private)
        self.assertEqual(set(p.floors), {"ground", "first"})
        self.assertGreaterEqual(len(p.floors["ground"]["zones"]), 3)       # the shared HA tests need these
        self.assertGreaterEqual(len(p.floors["first"]["zones"]), 2)
        self.assertEqual(set(p.demo), {z["id"] for f in p.floors.values() for z in f["zones"]})
        self.assertRegex(p.artwork["image"], r"^data:image/jpeg;base64,")
        self.assertEqual(set(p.artwork["paths"]), {"ground", "first"})
        self.assertIn("    demo: false\n", p.dashboard)

    def mutate(self, fn, expect):
        with tempfile.TemporaryDirectory() as tmp:
            d = self.copy(tmp)
            fn(d)
            with self.assertRaisesRegex(site_profile.ProfileError, expect):
                site_profile.load(d)

    def rewrite_json(self, path, fn):
        data = json.loads(path.read_text(encoding="utf-8"))
        fn(data)
        path.write_text(json.dumps(data), encoding="utf-8")

    def test_rejects_missing_or_wrong_profile_json(self):
        self.mutate(lambda d: (d / "profile.json").unlink(), "profile.json")
        self.mutate(lambda d: self.rewrite_json(d / "profile.json", lambda j: j.update(profile_version=2)), "version")
        self.mutate(lambda d: self.rewrite_json(d / "profile.json", lambda j: j.update(private="no")), "private")
        self.mutate(lambda d: self.rewrite_json(d / "profile.json", lambda j: j.update(name="")), "name")

    def test_rejects_bad_zones(self):
        def dup(j): j["ground"]["zones"].append(dict(j["ground"]["zones"][0]))
        self.mutate(lambda d: self.rewrite_json(d / "floorplans/zones.json", dup), "[Dd]uplicate")
        def wrong_prefix(j): j["ground"]["zones"][0]["id"] = "first.x"
        self.mutate(lambda d: self.rewrite_json(d / "floorplans/zones.json", wrong_prefix), "zone id")
        def bad_chars(j): j["ground"]["zones"][0]["id"] = "ground.Bad Id"
        self.mutate(lambda d: self.rewrite_json(d / "floorplans/zones.json", bad_chars), "zone id")
        def unknown_floor(j): j["attic"] = j["first"]
        self.mutate(lambda d: self.rewrite_json(d / "floorplans/zones.json", unknown_floor), "floor")
        def no_short_text(j): j["ground"]["zones"][0]["short"] = ""
        self.mutate(lambda d: self.rewrite_json(d / "floorplans/zones.json", no_short_text), "short")

    def test_rejects_zone_missing_in_svg(self):
        def drop(d):
            svg = (d / "floorplans/ground.svg").read_text(encoding="utf-8")
            (d / "floorplans/ground.svg").write_text(svg.replace('id="temp.ground.living"', 'id="x.ground.living"'), encoding="utf-8")
        self.mutate(drop, "temp.ground.living")

    def test_rejects_paths_leaving_the_profile(self):
        def escape(j): j["ground"]["svg"] = "../ground.svg"
        self.mutate(lambda d: self.rewrite_json(d / "floorplans/zones.json", escape), "svg")
        def absolute(j): j["ground"]["svg"] = "/etc/passwd"
        self.mutate(lambda d: self.rewrite_json(d / "floorplans/zones.json", absolute), "svg")

    def test_rejects_demo_mismatch(self):
        def extra(j): j["ground.nowhere"] = 20
        self.mutate(lambda d: self.rewrite_json(d / "demo-data/climate.json", extra), "demo")
        def missing(j): j.pop("ground.living")
        self.mutate(lambda d: self.rewrite_json(d / "demo-data/climate.json", missing), "demo")
        def boolean(j): j["ground.living"] = True
        self.mutate(lambda d: self.rewrite_json(d / "demo-data/climate.json", boolean), "demo")

    def test_rejects_bad_artwork(self):
        def png(j): j["image"] = "data:image/png;base64,AAAA"
        self.mutate(lambda d: self.rewrite_json(d / "overview/house.json", png), "artwork")
        def one_floor(j): j["paths"].pop("first")
        self.mutate(lambda d: self.rewrite_json(d / "overview/house.json", one_floor), "artwork")
        def bad_path(j): j["paths"]["ground"] = "M0 0 <script>"
        self.mutate(lambda d: self.rewrite_json(d / "overview/house.json", bad_path), "artwork")
        def height(j): j["height"] = 7
        self.mutate(lambda d: self.rewrite_json(d / "overview/house.json", height), "artwork")

    def test_rejects_dashboard_without_single_anchor(self):
        self.mutate(lambda d: (d / "dashboards/climate-dashboard.yaml").write_text("title: x\n", encoding="utf-8"), "dashboard")
        def twice(d):
            p = d / "dashboards/climate-dashboard.yaml"
            p.write_text(p.read_text(encoding="utf-8") + "    demo: false\n", encoding="utf-8")
        self.mutate(twice, "dashboard")


class BuildUsesTheProfileTest(unittest.TestCase):
    def test_default_build_uses_the_resolved_profile(self):
        generated = build_ha.render(ROOT, site=EXAMPLE)
        p = site_profile.load(EXAMPLE)
        for floor in p.floors.values():
            for zone in floor["zones"]:
                self.assertIn(zone["id"], generated)
        self.assertNotIn("__CHART_NAMES__", generated)

    def test_chart_names_come_from_the_profile_and_fall_back_to_the_zone_name(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp) / "profile"
            shutil.copytree(EXAMPLE, d)
            path = d / "floorplans/zones.json"
            zones = json.loads(path.read_text(encoding="utf-8"))
            zones["ground"]["zones"][0]["short"] = "ShortZ"
            path.write_text(json.dumps(zones), encoding="utf-8")
            generated = build_ha.render(ROOT, site=d)
            self.assertIn('"%s": "ShortZ"' % zones["ground"]["zones"][0]["id"], generated)
            names = json.loads(generated.split("const CHART_NAMES=",1)[1].split(";\n",1)[0])
            self.assertEqual(names, {zones["ground"]["zones"][0]["id"]: "ShortZ"})   # exactly the profile's, nothing built in

    def test_manifest_privacy_flag_follows_the_profile(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp) / "profile"
            shutil.copytree(EXAMPLE, d)
            archive = build_ha.build(Path(tmp) / "out", ROOT, source_commit="x", dirty=False, site=d)
            import zipfile
            self.assertFalse(json.loads(zipfile.ZipFile(archive).read("manifest.json"))["contains_private_floorplan"])
            self.rewrite = json.loads((d / "profile.json").read_text(encoding="utf-8"))
            self.rewrite["private"] = True
            (d / "profile.json").write_text(json.dumps(self.rewrite), encoding="utf-8")
            archive = build_ha.build(Path(tmp) / "out2", ROOT, source_commit="x", dirty=False, site=d)
            self.assertTrue(json.loads(zipfile.ZipFile(archive).read("manifest.json"))["contains_private_floorplan"])

    def test_digest_covers_the_profile(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp) / "profile"
            shutil.copytree(EXAMPLE, d)
            before = build_ha.design_digest(ROOT, site=d)
            zones = d / "floorplans/zones.json"
            zones.write_text(zones.read_text(encoding="utf-8") + " ", encoding="utf-8")
            self.assertNotEqual(before, build_ha.design_digest(ROOT, site=d))


class PublicProfileTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.example = self.root / "examples/site"
        shutil.copytree(EXAMPLE, self.example)

    def test_only_synthetic_checkout_passes(self):
        site_profile.check_public_checkout(self.root)
        (self.root / "site").mkdir()
        with self.assertRaisesRegex(site_profile.ProfileError, "site/"):
            site_profile.check_public_checkout(self.root)

    def test_private_flag_stops_build_before_loading_geometry(self):
        (self.example / "profile.json").write_text('{"private": true}')
        (self.example / "floorplans/zones.json").unlink()
        with self.assertRaisesRegex(site_profile.ProfileError, "synthetic"):
            site_profile.check_public_checkout(self.root)

    def test_linked_inputs_are_rejected_even_for_digest_only_files(self):
        (self.example / "extra").symlink_to(self.root / "missing")
        with self.assertRaisesRegex(site_profile.ProfileError, "link"):
            site_profile.check_public_checkout(self.root)


if __name__ == "__main__":
    unittest.main()
