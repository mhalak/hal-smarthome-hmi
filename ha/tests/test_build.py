import importlib.util
import json
import re
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("build_ha", ROOT/"tools/build_ha.py")
build_ha = importlib.util.module_from_spec(spec)
spec.loader.exec_module(build_ha)
spec = importlib.util.spec_from_file_location("site_profile", ROOT/"tools/site_profile.py")
site_profile = importlib.util.module_from_spec(spec)
spec.loader.exec_module(site_profile)

class BuildTest(unittest.TestCase):
    def test_artifact_allowlist_and_live_configuration(self):
        with tempfile.TemporaryDirectory() as tmp:
            archive = build_ha.build(tmp, source_commit="test-sha", dirty=False)
            with zipfile.ZipFile(archive) as z:
                self.assertEqual(set(z.namelist()), set(build_ha.RUNTIME))
                manifest = json.loads(z.read("manifest.json"))
                self.assertEqual(manifest["source_commit"],"test-sha")
                self.assertEqual(manifest["version"],"0.8.1")
                self.assertFalse(manifest["source_dirty"])
                profile = site_profile.load(site_profile.resolve(ROOT))
                self.assertEqual(manifest["contains_private_floorplan"], profile.private)
                self.assertEqual(manifest["site_profile"], profile.name)
                dashboard=z.read("climate-dashboard.yaml").decode()
                self.assertIn("demo: false", dashboard)
                artwork=json.loads(re.search(r"^    overview: (.+)$",dashboard,re.M).group(1))
                self.assertEqual(artwork,profile.artwork)
                self.assertNotIn(artwork["image"],z.read("www/smarthome-climate.js").decode())
                self.assertNotIn(artwork["paths"]["ground"],z.read("www/smarthome-climate.js").decode())
                self.assertNotIn("live.example", " ".join(z.namelist()))
                self.assertTrue(1 <= dashboard.count("source: live") <= len(profile.zone_ids()))
            first = archive.read_bytes()
            build_ha.build(tmp, source_commit="test-sha", dirty=False)
            self.assertEqual(first, archive.read_bytes())
            subprocess.run(["node","--check",str(Path(tmp)/"ha/www/smarthome-climate.js")],check=True)

    def test_room_labels_exist_in_both_floorplans_and_are_not_hidden_on_mobile(self):
        from xml.etree import ElementTree as ET
        generated=build_ha.render()
        floors=json.loads(generated.split("const FLOORS = ",1)[1].split(";\nconst PALETTE",1)[0])
        for data in floors.values():
            tree=ET.fromstring(data["svg"])
            for room in data["zones"]:
                found=False
                for group in tree.iter():
                    children=list(group)
                    for i,node in enumerate(children):
                        if node.get("id")=="temp."+room["id"]:
                            self.assertGreater(i,0)
                            label=children[i-1]
                            self.assertIn("room-label",label.get("class","").split())
                            self.assertEqual(label.text,room["name"])
                            found=True
                self.assertTrue(found,room["id"])
        self.assertNotRegex(generated,r"\.room-label\s*\{[^}]*display\s*:\s*none")
        self.assertNotRegex(generated,r"\.compact-label\s*\{[^}]*display\s*:\s*none")
        self.assertIn(".room-label.measured-label",generated)

    def test_zone_counts_and_source_geometry(self):
        profile = site_profile.load(site_profile.resolve(ROOT))
        generated = build_ha.render()
        floors = json.loads(generated.split("const FLOORS = ",1)[1].split(";\nconst PALETTE",1)[0])
        for k in floors:
            self.assertEqual(len(floors[k]["zones"]),len(profile.floors[k]["zones"]))
            normalize=lambda svg: re.sub(r"#[0-9a-fA-F]{6}", "#COLOR", svg)
            self.assertEqual(normalize(floors[k]["svg"]),normalize(profile.floors[k]["svg"]))
        self.assertNotIn("__CLIMATE_PALETTE__",generated)
        self.assertNotIn("@color:",generated)
        self.assertNotIn("callService(",generated)

    def test_floorplans_share_viewport_and_anchor_group(self):
        from xml.etree import ElementTree as ET
        ns={"s":"http://www.w3.org/2000/svg"}
        profile = site_profile.load(site_profile.resolve(ROOT))
        ground,first=[ET.fromstring(profile.floors[f]["svg"]) for f in ("ground","first")]
        self.assertEqual(ground.get("viewBox"),first.get("viewBox"))
        self.assertEqual(ground.find("s:g",ns).get("transform"),first.find("s:g",ns).get("transform"))

    def test_nothing_of_a_real_site_is_compiled_into_the_product_source(self):
        source=(ROOT/"ha/src/smarthome-climate.template.js").read_text(encoding="utf-8")
        self.assertEqual(source.count("__CHART_NAMES__"),1)
        # With a private profile present, none of its zone ids or names may be compiled into the product source.
        private=ROOT/"site/floorplans/zones.json"
        if private.exists():
            for floor in json.loads(private.read_text(encoding="utf-8")).values():
                for zone in floor["zones"]:
                    self.assertNotIn(zone["id"],source)
                    self.assertNotIn(zone["name"],source)

    def test_theme_update_is_consumed(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            shutil.copytree(ROOT/"ha",root/"ha")
            shutil.copytree(ROOT/"shared",root/"shared")
            shutil.copytree(ROOT/"examples",root/"examples")
            p=root/"shared/design/colors.json"
            colors=json.loads(p.read_text())
            colors["house"]="#123456"
            p.write_text(json.dumps(colors))
            generated=build_ha.render(root)
            self.assertIn("#123456",generated)
            self.assertNotIn("#49BDE9",generated)

if __name__ == "__main__":
    unittest.main()
