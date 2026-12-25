"""Verify the two pinned inputs before building, without repository access."""
import hashlib
import json
from pathlib import Path
import re

shared = Path(__file__).resolve().parents[1] / "shared"
lock = json.loads((shared / "design.lock.json").read_bytes())
if not re.fullmatch(r"[a-f0-9]{40}", lock["revision"]):
    raise SystemExit("Invalid design revision")
for name in ("colors.json", "climate-bands.json"):
    content = (shared / "design" / name).read_bytes()
    if hashlib.sha256(content).hexdigest() != lock["sha256"][name]:
        raise SystemExit(f"Design snapshot mismatch in {name}")
