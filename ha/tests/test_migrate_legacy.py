import copy
import importlib.util
import json
import subprocess
import unittest
from pathlib import Path
from xml.etree import ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("migrate_legacy", ROOT / "ha/tools/migrate_legacy.py")
migration = importlib.util.module_from_spec(spec)
spec.loader.exec_module(migration)


class MigrationTests(unittest.TestCase):
    def setUp(self):
        self.profile = migration.load(ROOT / "examples/site")
        self.mapping = {
            "floors": {"ground": "lower", "first": "upper"},
            "areas": {z: "area_" + str(i) for i, z in enumerate(self.profile.zone_ids())},
            "image_refs": {k: "/api/image/serve/example_" + k for k in ("overview", "ground", "first")},
            "overview_markers": {"ground": [0.25, 0.75], "first": [0.75, 0.25]},
        }

    def test_example_bundle_valid_and_neutral(self):
        geometry, sources, assets, report = migration.prepare(self.profile, self.mapping)
        self.assertEqual(geometry["geometry_version"], 1)
        self.assertEqual(report, {"pending_masks": [], "missing_image_refs": [], "missing_overview_markers": []})
        self.assertEqual(set(geometry["surfaces"]), {"overview", "ha:lower", "ha:upper"})
        for f in migration.FLOORS:
            surface = geometry["surfaces"]["ha:" + self.mapping["floors"][f]]
            self.assertEqual(len(surface["markers"]), 3)
            self.assertEqual(len(surface["masks"]), 3)
            self.assertEqual(set(surface["masks"]), set(sources["ha:" + self.mapping["floors"][f]]))
            doc = ET.fromstring(assets[f + ".svg"])
            self.assertEqual(doc.get("width"), "400")
            self.assertEqual(doc.get("height"), "300")
            self.assertFalse(any(n.tag.endswith("text") for n in doc.iter()))
        self.assertTrue(assets["house.jpg"].startswith(b"\xff\xd8"))

    def test_compound_source_preserved_and_bound(self):
        path = "M0 0 L100 0 L100 100 L0 100 Z\nM20 20 L40 20 L40 40 L20 40 Z"
        self.profile.artwork["paths"]["ground"] = path
        geometry, sources, assets, report = migration.prepare(self.profile, self.mapping)
        raw = sources["overview"]["ha:lower"]
        self.assertEqual(raw["svg_path"], path)
        self.assertEqual(len(raw["rings"]), 2)
        self.assertNotIn("ha:lower", geometry["surfaces"]["overview"]["masks"])
        overview = geometry["surfaces"]["overview"]
        self.assertEqual(overview["bindings"], {"mask_1": "ha:lower", "mask_2": "ha:upper"})
        self.assertEqual(overview["regions"]["mask_1"], {"fill_rule": "evenodd", "rings": raw["rings"]})
        self.assertEqual(report["pending_masks"], [])
        doc = ET.fromstring(assets["overview-masks.svg"])
        paths = list(doc)
        self.assertEqual(paths[0].get("d"), " ".join(path.split()))
        self.assertEqual(paths[0].get("fill-rule"), "evenodd")
        self.assertEqual(paths[0].get("id"), "mask_1")
        script = "const i=require(process.argv[1]);console.log(JSON.stringify(i.parse(require('fs').readFileSync(0,'utf8'))));"
        parsed = json.loads(subprocess.check_output(
            ["node", "-e", script, str(ROOT / "ha/src/climate-svg-import.js")],
            input=assets["overview-masks.svg"]))
        self.assertEqual(parsed["errors"], [])
        self.assertEqual(parsed["regions"], overview["regions"])

    def test_excessive_compound_mask_pending_without_source_loss(self):
        path = " ".join(["M0 0 L100 0 L100 100 L0 100 Z"] * 65)
        self.profile.artwork["paths"]["ground"] = path
        geometry, sources, assets, report = migration.prepare(self.profile, self.mapping)
        self.assertEqual(sources["overview"]["ha:lower"]["svg_path"], path)
        self.assertNotIn("mask_1", geometry["surfaces"]["overview"]["bindings"])
        self.assertEqual(report["pending_masks"][0]["target"], "ha:lower")
        self.assertIn("mask_2", geometry["surfaces"]["overview"]["bindings"])
        self.assertIn(path.encode(), assets["overview-masks.svg"])

    def test_invalid_mapping_and_image_rejected(self):
        for mutate in (
            lambda m: m["areas"].pop(next(iter(m["areas"]))),
            lambda m: m["floors"].update(first="lower"),
            lambda m: m["image_refs"].update(ground="https://example.invalid/a"),
            lambda m: m["overview_markers"].update(first=[2, 0]),
        ):
            with self.subTest(mutate=mutate):
                mapping = copy.deepcopy(self.mapping)
                mutate(mapping)
                with self.assertRaises(ValueError):
                    migration.prepare(self.profile, mapping)

    def test_unconfigured_image_and_markers(self):
        self.mapping.pop("image_refs")
        self.mapping.pop("overview_markers")
        geometry, _, _, report = migration.prepare(self.profile, self.mapping)
        self.assertTrue(all(s["image"] is None for s in geometry["surfaces"].values()))
        self.assertEqual(report["missing_image_refs"], ["first", "ground", "overview"])
        self.assertEqual(report["missing_overview_markers"], ["first", "ground"])

    def test_linear_path_viewbox_and_rejections(self):
        self.assertEqual(migration.rings("M20 10 H40 V30 H20 Z", (20, 10, 20, 20)),
                         [[[0, 0], [1, 0], [1, 1], [0, 1]]])
        for path in ("M0 0 C1 2 3 4 Z", "m0 0 l10 10 z", "M0 0 H10 V10", "M0 0 H99 V10 Z"):
            with self.subTest(path=path), self.assertRaises(ValueError):
                migration.rings(path, (0, 0, 10, 10))


if __name__ == "__main__":
    unittest.main()
