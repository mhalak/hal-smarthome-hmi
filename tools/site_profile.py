#!/usr/bin/env python3
"""Site profile loader (#116): everything specific to one building lives in a profile directory, never in the product.

A profile is a directory with a fixed layout:
  profile.json                     {"profile_version": 1, "name": str, "private": bool}
  floorplans/zones.json + ground.svg + first.svg
  overview/house.json              illustration (JPEG data URI) and one mask path per floor
  demo-data/climate.json           simulated temperatures keyed by zone id
  dashboards/climate-dashboard.yaml  the dashboard with its real entity bindings

Resolution order: explicit `site`, the SMARTHOME_SITE_DIR environment variable, `site/` (a private checkout may keep
its profile there; the public repository ignores it), then the synthetic `examples/site/` that ships with the product.
A named profile that does not exist is an error; it is never silently replaced by the example."""
import json
import os
import re
from pathlib import Path
from xml.etree import ElementTree

ROOT = Path(__file__).resolve().parents[1]
PROFILE_VERSION = 1
FLOORS = ("ground", "first")
ZONE_ID = re.compile(r"[a-z0-9_.]+\Z")
PATH_DATA = re.compile(r"[MLZ0-9\s.,-]+\Z", re.I)
JPEG = re.compile(r"data:image/jpeg;base64,[A-Za-z0-9+/]+={0,2}\Z")
ANCHOR = "    demo: false\n"


class ProfileError(ValueError):
    pass


class Profile:
    def __init__(self, root, version, name, private, floors, demo, artwork, dashboard):
        self.root, self.version, self.name, self.private = root, version, name, private
        self.floors, self.demo, self.artwork, self.dashboard = floors, demo, artwork, dashboard

    def zone_ids(self):
        return [z["id"] for f in self.floors.values() for z in f["zones"]]


def resolve(root=ROOT, site=None, env=None):
    env = os.environ if env is None else env
    root = Path(root)
    if site:
        chosen = Path(site)
        if not chosen.is_dir():
            raise ProfileError("site profile directory does not exist: %s" % chosen)
        return chosen
    named = env.get("SMARTHOME_SITE_DIR")
    if named:
        chosen = Path(named)
        if not chosen.is_dir():
            raise ProfileError("SMARTHOME_SITE_DIR does not exist: %s" % chosen)
        return chosen
    for candidate in (root / "site", root / "examples/site"):
        if candidate.is_dir():
            return candidate
    raise ProfileError("no site profile found (expected site/ or examples/site/)")


def _read_json(path, what):
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as e:
        raise ProfileError("%s unreadable: %s" % (what, e))


def check_public_checkout(root=ROOT):
    """Fail before CI builds, hashes or runs tests against local site inputs."""
    local = root / "site"
    if local.is_symlink() or local.exists():
        raise ProfileError("public checkout must exclude site/")
    example = root / "examples/site"
    if (example.parent.is_symlink() or example.is_symlink()
            or any(path.is_symlink() for path in example.rglob("*"))):
        raise ProfileError("example profile must not contain symbolic links")
    meta = _read_json(example / "profile.json", "example profile")
    if not isinstance(meta, dict) or meta.get("private") is not False:
        raise ProfileError("public CI requires a synthetic profile marked private=false")


def load(profile_dir):
    d = Path(profile_dir)
    meta_path = d / "profile.json"
    if not meta_path.is_file():
        raise ProfileError("profile.json is missing in %s" % d)
    meta = _read_json(meta_path, "profile.json")
    if not isinstance(meta, dict) or meta.get("profile_version") != PROFILE_VERSION:
        raise ProfileError("unsupported profile version (expected %d)" % PROFILE_VERSION)
    name = meta.get("name")
    if not isinstance(name, str) or not name.strip() or len(name) > 64:
        raise ProfileError("profile name must be 1..64 characters")
    if not isinstance(meta.get("private"), bool):
        raise ProfileError("profile 'private' must be true or false")

    zones = _read_json(d / "floorplans/zones.json", "floorplans/zones.json")
    if not isinstance(zones, dict) or set(zones) != set(FLOORS):
        raise ProfileError("unexpected floors (need exactly %s)" % ", ".join(FLOORS))
    demo = _read_json(d / "demo-data/climate.json", "demo-data/climate.json")
    floors, seen = {}, set()
    for floor in FLOORS:
        spec = zones[floor]
        if not isinstance(spec, dict) or not isinstance(spec.get("label"), str) or not spec["label"]:
            raise ProfileError("floor %s needs a label" % floor)
        if spec.get("svg") != floor + ".svg":
            raise ProfileError("invalid svg path for floor %s: %r" % (floor, spec.get("svg")))
        svg_path = d / "floorplans" / spec["svg"]       # exactly "ground.svg" / "first.svg": nothing can leave the profile
        try:
            svg = svg_path.read_text(encoding="utf-8")
            doc = ElementTree.fromstring(svg)
        except (OSError, ElementTree.ParseError) as e:
            raise ProfileError("floor plan %s unreadable: %s" % (spec["svg"], e))
        ids = [n.attrib["id"] for n in doc.iter() if "id" in n.attrib]
        if len(ids) != len(set(ids)):
            raise ProfileError("Duplicate SVG id in %s" % spec["svg"])
        rooms = []
        for zone in spec.get("zones", []):
            key = zone.get("id") if isinstance(zone, dict) else None
            if not isinstance(key, str) or not ZONE_ID.match(key) or not key.startswith(floor + "."):
                raise ProfileError("invalid zone id: %r" % (key,))
            if key in seen:
                raise ProfileError("Duplicate zone id: " + key)
            if not isinstance(zone.get("name"), str) or not zone["name"]:
                raise ProfileError("zone %s needs a name" % key)
            if "short" in zone and (not isinstance(zone["short"], str) or not zone["short"]):
                raise ProfileError("zone %s has an empty short name" % key)
            for prefix in ("zone.", "temp."):
                if prefix + key not in ids:
                    raise ProfileError("Missing SVG element %s%s in %s" % (prefix, key, spec["svg"]))
            seen.add(key)
            rooms.append(dict(zone))
        floors[floor] = {"label": spec["label"], "svg": svg, "zones": rooms}
    if not isinstance(demo, dict) or set(demo) != seen or any(
            isinstance(v, bool) or not isinstance(v, (int, float)) for v in demo.values()):
        raise ProfileError("demo data must give one number for exactly every zone")

    artwork = _read_json(d / "overview/house.json", "overview/house.json")
    if (not isinstance(artwork, dict) or artwork.get("height", 1024) not in (1024, 1152)
            or not isinstance(artwork.get("image"), str) or not JPEG.match(artwork["image"])
            or not isinstance(artwork.get("paths"), dict) or set(artwork["paths"]) != set(FLOORS)
            or any(not isinstance(p, str) or not PATH_DATA.match(p) for p in artwork["paths"].values())):
        raise ProfileError("invalid overview artwork (JPEG data URI, height 1024/1152, one M/L/Z path per floor)")

    try:
        dashboard = (d / "dashboards/climate-dashboard.yaml").read_text(encoding="utf-8")
    except OSError as e:
        raise ProfileError("dashboard unreadable: %s" % e)
    if dashboard.count(ANCHOR) != 1:
        raise ProfileError("dashboard needs exactly one %r anchor" % ANCHOR.strip())
    return Profile(d, meta["profile_version"], name, meta["private"], floors, demo, artwork, dashboard)
