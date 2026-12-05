#!/usr/bin/env python3
"""Validate existing reference assets; not a firmware build."""
import json
import re
from pathlib import Path
from xml.etree import ElementTree

root = Path(__file__).resolve().parents[1]
palette = json.loads((root/"shared/design/colors.json").read_text())
assert palette and all(re.fullmatch(r"#[0-9a-fA-F]{6}", v) for v in palette.values())
svgs = list((root/"hmi/assets/design").glob("*.svg"))
assert svgs, "Missing HMI visual references"
for p in svgs:
    ElementTree.parse(p)
for p in (root/"hmi/docs/design").glob("*.md"):
    for link in re.findall(r"\]\(([^)]+\.svg)\)", p.read_text(encoding="utf-8")):
        if not (p.parent/link).is_file():
            raise FileNotFoundError(f"{p}: {link}")
print(f"Validated {len(svgs)} HMI SVG reference assets and shared palette.")
