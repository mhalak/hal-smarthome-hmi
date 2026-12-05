# Example site profile

A synthetic two-floor house with generic English zone names, a flat generated illustration and invented entity ids. It is what CI and every new checkout build against. Nothing here describes a real building.

## Using your own building
A **site profile** is a directory with this layout (version 1, validated by `tools/site_profile.py`):

```
profile.json                       {"profile_version": 1, "name": "my-house", "private": true}
floorplans/zones.json              floors "ground" and "first": label, svg, zones [{id, name, short?}]
floorplans/ground.svg first.svg    one path "zone.<id>" and one text "temp.<id>" per zone, preceded by a ".room-label" text
overview/house.json                {"image": JPEG data URI, "paths": {"ground": "M.. L.. Z", "first": ...}, "height": 1152}
demo-data/climate.json             one simulated number per zone id
dashboards/climate-dashboard.yaml  your real entity bindings; must contain the line "    demo: false" exactly once
```
Copy this directory, edit it, and point the tools at it. The first match wins:

1. `python tools/build_ha.py --site /path/to/profile`
2. the `SMARTHOME_SITE_DIR` environment variable
3. a `site/` directory in the checkout (ignored by Git in the public repository, so you cannot commit it by accident)
4. this `examples/site/` profile

A profile that is named but missing is an error; it never silently falls back to the example. Keep a real profile private: it can describe your rooms, your family and your devices. Set `"private": true` so the build manifest says the artifact contains a private floor plan.

## Public export

`python3 tools/export_public.py --check-only` scans the tracked files; `--out <new dir>` writes the public tree (the private
`site/` profile left out and `/site/` added to `.gitignore`). It refuses a dirty tree (`--allow-dirty` for checks only) and
writes nothing while any error remains. Forbidden terms are derived from the private profile at run time (zone ids and
names, entity ids, profile name, artwork fingerprint, copies of profile files) and never printed. Private extras go in
`site/export-forbidden.txt` (`warn:` prefix = warning); `site/export-allow.txt` lists derived terms to ignore. The tool never
pushes or changes visibility.

If renaming identifiers for a new export, use the optional `--rename OLD=NEW` flag. Binary files are unchanged and colliding paths stop the export. The scan runs on the original names.
