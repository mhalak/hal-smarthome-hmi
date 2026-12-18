#!/usr/bin/env python3
"""Build the private HA frontend artifact; never deploy or touch HMI files."""
import hashlib
import json
import re
import subprocess
import sys
import zipfile
from pathlib import Path
from xml.etree import ElementTree

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
import site_profile  # noqa: E402  (tools/ is not a package; same directory)
RUNTIME = ("www/smarthome-climate.js", "climate-dashboard.yaml", "manifest.json")
COLOR = re.compile(r"#[0-9a-fA-F]{6}\Z")

def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))

def render(root=ROOT, site=None):
    profile = site_profile.load(site_profile.resolve(root, site=site))
    shared = root / "shared"
    colors = read_json(shared / "design/colors.json")
    if not colors or not all(isinstance(v, str) and COLOR.fullmatch(v) for v in colors.values()):
        raise ValueError("Invalid shared color tokens")
    old = {"background":"#10171F", "header":"#202B37", "surface":"#151E28",
           "border":"#344251", "solar":"#EDC35B", "house":"#49BDE9",
           "grid":"#65D2A7", "battery":"#A6A0FA"}
    replacements = {v: colors[k] for k, v in old.items()}
    def svg_theme(s):
        return re.sub(r"#[0-9A-F]{6}", lambda m: replacements.get(m.group(), m.group()), s)
    bands = read_json(shared / "design/climate-bands.json")
    def resolve(band, key):
        value = colors[band[key+"Token"]] if key+"Token" in band else band[key]
        if not isinstance(value, str) or not COLOR.fullmatch(value):
            raise ValueError("Invalid climate color")
        return value
    if len(bands) != 9:
        raise ValueError("Expected eight temperature bands and one no-data band")
    limits = [b["upperExclusive"] for b in bands[:-1]]
    if limits != [8, 15, 20, 22, 24, 28, 32, None] or "upperExclusive" in bands[-1]:
        raise ValueError("Invalid climate limits")
    labels = [b["label"] for b in bands]
    if not all(isinstance(label, str) and label for label in labels):
        raise ValueError("Invalid climate band label")
    palette = [[resolve(b, "fill"), resolve(b, "text"), resolve(b, "mask")] for b in bands]
    floors, chart_names = {}, {}
    for floor, spec in profile.floors.items():
        rooms = []
        for zone in spec["zones"]:
            rooms.append({"id": zone["id"], "name": zone["name"], "demo": profile.demo[zone["id"]]})
            if "short" in zone:
                chart_names[zone["id"]] = zone["short"]
        floors[floor] = {"label": spec["label"], "svg": svg_theme(spec["svg"]), "zones": rooms}
    source = (root / "ha/src/smarthome-climate.template.js").read_text(encoding="utf-8")
    modules = ("climate-geometry", "history", "climate-svg-import", "climate-editor",
               "climate-editor-panel", "climate-editor-dom", "climate-card-editor")
    helpers = "\n".join((root / "ha/src" / (name + ".js")).read_text(encoding="utf-8") for name in modules)
    source = source.replace("class SmartHomeClimateCard", helpers + "\nclass SmartHomeClimateCard", 1)
    if source.count("__CLIMATE_PALETTE__") != 1:
        raise ValueError("Missing or repeated palette marker")
    source = source.replace("__CLIMATE_PALETTE__", json.dumps(palette))
    if source.count("__CHART_NAMES__") != 1:
        raise ValueError("Missing or repeated chart names marker")
    source = source.replace("__CHART_NAMES__", json.dumps(chart_names, ensure_ascii=False))
    for marker, value in (("__CLIMATE_LIMITS__", limits), ("__CLIMATE_LABELS__", labels)):
        if source.count(marker) != 1:
            raise ValueError("Missing or repeated climate marker: " + marker)
        source = source.replace(marker, json.dumps(value, ensure_ascii=False))
    source = re.sub(r"@color:([a-z_]+)@", lambda m: colors[m.group(1)], source)
    if "@color:" in source:
        raise ValueError("Unresolved color token")
    return "/* Generated SmartHome Climate Lab V0.8.1; see ha/src and shared/. */\nconst FLOORS = "+json.dumps(floors, ensure_ascii=False)+";\n"+source

def design_digest(root=ROOT, site=None):
    """Covers the shared design AND the site profile, so a different building never shares a digest."""
    profile_dir = site_profile.resolve(root, site=site)
    entries = [(p.relative_to(root).as_posix(), p) for p in (root / "shared").rglob("*") if p.is_file()]
    entries += [("site:" + p.relative_to(profile_dir).as_posix(), p) for p in profile_dir.rglob("*")
                if p.is_file() and not {"tests", "docs"} & set(p.relative_to(profile_dir).parts[:1])]
    h = hashlib.sha256()
    for name, p in sorted(entries):
        h.update(name.encode()+b"\0")
        h.update(hashlib.sha256(p.read_bytes()).digest())
    return h.hexdigest()

def preview_html(profile):
    zones = {z: {"source": "demo"} for z in profile.zone_ids()}
    return ("<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
            "<title>SmartHome Climate Lab preview</title><style>body{margin:0;padding:8px;background:#10171F;color:white}main{max-width:760px;margin:auto}</style></head>"
            "<body><main><smarthome-climate-card></smarthome-climate-card></main><script type=\"module\">import './ha/www/smarthome-climate.js';"
            "document.querySelector('smarthome-climate-card').setConfig({overview:"+json.dumps(profile.artwork, separators=(",", ":"))
            +",zones:"+json.dumps(zones, separators=(",", ":"))+"});</script></body></html>\n")

def build(output, root=ROOT, source_commit=None, dirty=None, site=None):
    output = Path(output)
    profile = site_profile.load(site_profile.resolve(root, site=site))
    if source_commit is None:
        source_commit = subprocess.check_output(["git","rev-parse","HEAD"], cwd=root, text=True).strip()
    if dirty is None:
        dirty = bool(subprocess.check_output(["git","status","--porcelain"], cwd=root, text=True).strip())
    manifest = {"product":"ha","version":"0.8.1","source_commit":source_commit,
                "source_dirty":dirty,"shared_sha256":design_digest(root, site),
                "site_profile":profile.name, "contains_private_floorplan":profile.private, "files":list(RUNTIME)}
    # Artwork stays in the dashboard configuration of the site profile, not in the served JS.
    dashboard = profile.dashboard.replace("    demo: false\n", "    demo: false\n    overview: "+json.dumps(profile.artwork, separators=(",",":"))+"\n", 1)
    files = {
        RUNTIME[0]: render(root, site).encode("utf-8"),
        RUNTIME[1]: dashboard.encode("utf-8"),
        RUNTIME[2]: (json.dumps(manifest, indent=2)+"\n").encode("utf-8"),
    }
    for name, content in files.items():
        target = output/"ha"/name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(content)
    (output/"preview.html").write_text(preview_html(profile), encoding="utf-8")   # local preview, not part of the artifact
    archive = output/"ha-frontend.zip"
    with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED) as z:
        for name, data in files.items():
            info = zipfile.ZipInfo(name)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            z.writestr(info, data)
    return archive

if __name__ == "__main__":
    import argparse
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--site", help="site profile directory (default: $SMARTHOME_SITE_DIR, site/, examples/site/)")
    args = ap.parse_args()
    print(build(ROOT/"dist", site=args.site))
