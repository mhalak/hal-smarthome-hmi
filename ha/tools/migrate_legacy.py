#!/usr/bin/env python3
"""Prepare a local, private migration bundle from a compiled site profile."""
import argparse
import base64
import json
import math
import re
import subprocess
import sys
from pathlib import Path
from xml.etree import ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools.site_profile import FLOORS, load

TOKEN = re.compile(r"[MLHVZ]|[-+]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][-+]?\d+)?")
SVG = "{http://www.w3.org/2000/svg}"
ID = re.compile(r"[A-Za-z0-9_-]+\Z")


def rings(path, box):
    """Read closed absolute linear SVG subpaths; never guess unsupported curves."""
    tokens = TOKEN.findall(path)
    if TOKEN.sub("", path).strip(" ,\t\r\n"):
        raise ValueError("unsupported SVG path syntax")
    x, y, w, h = box
    result, ring, current, cmd = [], None, None, None
    i = 0
    while i < len(tokens):
        t = tokens[i]
        if t in "MLHVZ":
            cmd = t
            i += 1
        if cmd == "Z":
            if ring is None or len(ring) < 3:
                raise ValueError("unclosed or empty ring")
            if ring[-1] == ring[0]:
                ring.pop()
            result.append(ring)
            ring, current, cmd = None, None, None
            continue
        if cmd not in ("M", "L", "H", "V"):
            raise ValueError("expected path command")
        n = 2 if cmd in ("M", "L") else 1
        try:
            coords = [float(v) for v in tokens[i:i+n]]
            if len(coords) != n:
                raise ValueError()
        except ValueError:
            raise ValueError("missing coordinate") from None
        i += n
        if cmd == "M":
            if ring is not None:
                raise ValueError("unclosed ring")
            ring = []
            cmd = "L"
        if ring is None:
            raise ValueError("expected move command")
        if n == 2:
            current = coords
        elif cmd == "H":
            current = [coords[0], current[1]]
        else:
            current = [current[0], coords[0]]
        p = [(current[0]-x)/w, (current[1]-y)/h]
        if not all(math.isfinite(v) and 0 <= v <= 1 for v in p):
            raise ValueError("coordinate outside image")
        if not ring or p != ring[-1]:
            ring.append(p)
    if ring is not None or not result:
        raise ValueError("expected closed path")
    return result


def validate_mapping(profile, mapping):
    floors, areas = mapping["floors"], mapping["areas"]
    for obj, expected in ((floors, set(FLOORS)), (areas, set(profile.zone_ids()))):
        if not isinstance(obj, dict) or set(obj) != expected:
            raise ValueError("mapping must cover every legacy floor and zone exactly")
        if any(not isinstance(v, str) or not ID.fullmatch(v) or v in
               {"__proto__", "constructor", "prototype"} for v in obj.values()):
            raise ValueError("invalid HA registry ID")
        if len(set(obj.values())) != len(obj):
            raise ValueError("duplicate HA registry ID")
    return floors, areas


def validate_surface(surface, ids):
    # Use the exact production validator rather than a second implementation
    # of the topology and cardinality constraints.
    script = """
const g=require(process.argv[1]), fs=require('node:fs');
const {surface,ids}=JSON.parse(fs.readFileSync(0,'utf8'));
console.log(JSON.stringify(g.normalizeSurface(surface,ids)));
"""
    proc = subprocess.run(
        ["node", "-e", script, str(ROOT / "ha/src/climate-geometry.js")],
        input=json.dumps({"surface": surface, "ids": ids}), text=True,
        capture_output=True, check=True)
    return json.loads(proc.stdout)


def prepare(profile, mapping):
    floors, areas = validate_mapping(profile, mapping)
    refs = mapping.get("image_refs", {})
    if not isinstance(refs, dict) or set(refs) - {"overview", *FLOORS}:
        raise ValueError("unknown image reference key")
    overview_markers = mapping.get("overview_markers", {})
    if not isinstance(overview_markers, dict) or set(overview_markers) - set(FLOORS):
        raise ValueError("unknown overview marker floor")
    geometry = {"geometry_version": 1, "surfaces": {}}
    sources, assets, pending = {}, {}, []

    def surface(key, legacy, width, height, markers, paths):
        cfg = {"image": {"ref": refs[legacy], "width": width, "height": height}
               if legacy in refs else None, "markers": markers, "masks": {}}
        ids = list(set(markers) | set(paths))
        sources[key] = paths
        # Legacy overview is explicitly even-odd. Retain the whole compound
        # shape in the imported-region representation, with a stable local ID.
        # Room polygons remain editable; do not assume parity semantics for
        # compound room SVG paths.
        if legacy == "overview":
            cfg["regions"] = {}
            cfg["bindings"] = {}
            root = ET.Element(SVG + "svg", {"viewBox": f"0 0 {width} {height}"})
            for index, (target, raw) in enumerate(paths.items(), 1):
                region = "mask_" + str(index)
                cfg["regions"][region] = {"fill_rule": "evenodd", "rings": raw["rings"]}
                cfg["bindings"][region] = target
                ET.SubElement(root, SVG + "path", {"id": region, "fill-rule": "evenodd",
                                                   "d": " ".join(raw["svg_path"].split())})
            assets["overview-masks.svg"] = ET.tostring(root, encoding="utf-8")
        else:
            for target, raw in paths.items():
                if len(raw["rings"]) != 1:
                    pending.append({"surface": key, "target": target,
                                    "reason": "compound room path requires topology review"})
                    continue
                cfg["masks"][target] = [{"outer": raw["rings"][0], "holes": []}]
        clean = validate_surface(cfg, ids)["surface"]
        if clean["image"] != cfg["image"] or clean["markers"] != cfg["markers"]:
            raise ValueError("invalid image reference, dimensions or marker")
        for target in cfg["masks"].keys() - clean["masks"].keys():
            pending.append({"surface": key, "target": target,
                            "reason": "mask outside runtime validation limits"})
        for region, target in cfg.get("bindings", {}).items():
            if region not in clean.get("bindings", {}):
                pending.append({"surface": key, "target": target,
                                "reason": "mask outside imported region validation limits"})
        geometry["surfaces"][key] = clean

    ET.register_namespace("", SVG[1:-1])
    artwork = profile.artwork
    height = artwork.get("height", 1024)
    assets["house.jpg"] = base64.b64decode(artwork["image"].split(",", 1)[1], validate=True)
    overview_paths = {}
    for f in FLOORS:
        path = artwork["paths"][f]
        overview_paths["ha:" + floors[f]] = {"svg_path": path, "view_box": [0, 0, 1536, height],
                                              "rings": rings(path, (0, 0, 1536, height))}
    surface("overview", "overview", 1536, height,
            {"ha:" + floors[f]: p for f, p in overview_markers.items()}, overview_paths)

    for f in FLOORS:
        doc = ET.fromstring(profile.floors[f]["svg"])
        box = tuple(map(float, doc.attrib["viewBox"].split()))
        x, y, w, h = box
        if not (w.is_integer() and h.is_integer() and 0 < w <= 16384 and 0 < h <= 16384):
            raise ValueError("unsupported floor plan dimensions")
        if any(n.get("transform") not in (None, "translate(0 0)") for n in doc.iter()):
            raise ValueError("unsupported floor plan transform")
        nodes = {n.get("id"): n for n in doc.iter() if n.get("id")}
        markers, paths = {}, {}
        for z in profile.floors[f]["zones"]:
            legacy = z["id"]
            target = areas[legacy]
            temp, room = nodes["temp." + legacy], nodes["zone." + legacy]
            markers[target] = [(float(temp.attrib["x"])-x)/w, (float(temp.attrib["y"])-y)/h]
            path = room.attrib["d"]
            paths[target] = {"svg_path": path, "view_box": box, "rings": rings(path, box)}
        # Render-only artwork: remove dynamic labels and interactive attributes.
        # Strict allowlist for the current profile format (no scripts/links).
        for parent in doc.iter():
            for child in list(parent):
                classes = child.get("class", "").split()
                if "room-label" in classes or "room-temp" in classes:
                    parent.remove(child)
        allowed = {"viewBox", "d", "fill", "stroke", "stroke-width", "stroke-linejoin",
                   "stroke-linecap", "stroke-dasharray", "opacity", "x", "y",
                   "font-size", "font-weight", "text-anchor", "transform"}
        for n in doc.iter():
            if n.tag not in {SVG+t for t in ("svg", "g", "path", "text")}:
                raise ValueError("unsupported floor plan element")
            for attr in list(n.attrib):
                if attr not in allowed:
                    del n.attrib[attr]
                elif "url(" in n.attrib[attr].lower():
                    raise ValueError("external SVG reference")
        doc.set("width", str(int(w)))
        doc.set("height", str(int(h)))
        assets[f + ".svg"] = ET.tostring(doc, encoding="utf-8")
        surface("ha:" + floors[f], f, int(w), int(h), markers, paths)

    report = {"pending_masks": pending, "missing_image_refs": sorted({"overview", *FLOORS} - refs.keys()),
              "missing_overview_markers": sorted(set(FLOORS) - overview_markers.keys())}
    return geometry, sources, assets, report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--site", type=Path, required=True)
    parser.add_argument("--mapping", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    output = args.output.resolve()
    if output == ROOT or ROOT in output.parents:
        parser.error("migration output must be outside the repository")
    if output.exists():
        parser.error("output must be a new directory")
    geometry, sources, assets, report = prepare(load(args.site), json.loads(args.mapping.read_text()))
    output.mkdir(mode=0o700, parents=True, exist_ok=False)
    for name, payload in assets.items():
        (output / name).write_bytes(payload)
    for name, payload in (("geometry", geometry), ("mask-source", sources), ("report", report)):
        (output / (name + ".json")).write_text(json.dumps(payload, indent=2) + "\n")
    print("Private bundle prepared; review report.json before applying.")


if __name__ == "__main__":
    main()
