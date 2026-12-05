#!/usr/bin/env python3
"""Interface catalog traceability (#75, #63).

Compares hmi/firmware/architecture/interfaces.json with the real headers, tests and the inventory table in
hmi/docs/architecture/component-interfaces.md. Checks:
  * every catalog interface appears in the document inventory with the same leading state, and vice versa;
  * every listed header and test file exists;
  * an IMPLEMENTED operation is declared in one of the interface's headers; a PLANNED operation is not
    declared or defined anywhere in the firmware sources (a placeholder must not pretend to exist);
  * PROPOSED interfaces have no headers and no implemented operation; IMPLEMENTED interfaces have no PLANNED
    operation and at least one test (external interfaces are exempt); PARTIAL ones name an owner and an issue;
  * every public header (INCLUDE_DIRS) of a project component is claimed by an interface or listed in
    "unclaimed_public_headers" with a reason, so a new public API cannot appear without a catalog entry.
Pure standard-library Python, no firmware build, no network.
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_architecture as arch  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT / "hmi" / "firmware"
STATES = {"IMPLEMENTED", "PARTIAL", "PLANNED", "PROPOSED"}
OP_STATES = {"IMPLEMENTED", "PLANNED"}
ROW_RE = re.compile(r"^\|\s*(I-[A-Z0-9-]+)\b[^|]*\|[^|]*\|[^|]*\|\s*([^|]+?)\s*\|\s*$", re.M)


def doc_states(text: str) -> dict[str, str]:
    return {m.group(1): m.group(2) for m in ROW_RE.finditer(text)}


def check(catalog: dict, doc_text: str, components: Path, extra: list[Path], repo: Path) -> list[str]:
    errors: list[str] = []
    comps = arch.discover([components] + list(extra))
    all_text = "\n".join(t for c in comps.values() for t in c.files.values())
    interfaces = catalog.get("interfaces", [])
    ids = [i.get("id", "") for i in interfaces]
    for dup in sorted({x for x in ids if ids.count(x) > 1}):
        errors.append(f"duplicate interface id {dup}")
    docs = doc_states(doc_text)
    for i in interfaces:
        iid = i.get("id", "?")
        status = i.get("status")
        if status not in STATES:
            errors.append(f"{iid}: unknown status {status!r}")
            continue
        if not str(i.get("owner", "")).strip() or not str(i.get("issue", "")).strip():
            errors.append(f"{iid}: owner and issue are required")
        if iid not in docs:
            errors.append(f"{iid}: missing from the document inventory")
        elif not re.match(rf"{status}\b", docs[iid]):
            errors.append(f"{iid}: document state '{docs[iid]}' does not start with catalog status {status}")
        headers_text = ""
        for h in i.get("headers", []):
            p = components / h
            if not p.is_file():
                errors.append(f"{iid}: header does not exist: {h}")
            else:
                headers_text += p.read_text(encoding="utf-8", errors="replace")
        for t in i.get("tests", []):
            if not (repo / t).is_file():
                errors.append(f"{iid}: test does not exist: {t}")
        ops = i.get("operations", [])
        for op in ops:
            name, state = op.get("name", ""), op.get("state")
            if state not in OP_STATES:
                errors.append(f"{iid}: operation {name} has unknown state {state!r}")
                continue
            found_here = re.search(rf"\b{re.escape(name)}\b", headers_text) is not None
            if state == "IMPLEMENTED" and not found_here:
                errors.append(f"{iid}: implemented operation {name} is not declared in its headers")
            if state == "PLANNED" and re.search(rf"\b{re.escape(name)}\b", all_text):
                errors.append(f"{iid}: planned operation {name} already appears in the firmware sources; update the catalog")
        states = {o.get("state") for o in ops}
        if status == "PROPOSED" and (i.get("headers") or "IMPLEMENTED" in states):
            errors.append(f"{iid}: a PROPOSED interface must not have headers or implemented operations")
        if status == "IMPLEMENTED":
            if "PLANNED" in states:
                errors.append(f"{iid}: IMPLEMENTED interface has PLANNED operations")
            if i.get("owner") != "external" and not i.get("tests"):
                errors.append(f"{iid}: IMPLEMENTED interface needs at least one test")
    for iid in sorted(set(docs) - set(ids)):
        errors.append(f"{iid}: in the document inventory but not in the catalog")
    claimed = {h for i in interfaces for h in i.get("headers", [])}
    unclaimed = {}
    for u in catalog.get("unclaimed_public_headers", []):
        if not str(u.get("reason", "")).strip():
            errors.append(f"unclaimed header needs a reason: {u.get('header')}")
        unclaimed[u.get("header")] = u
    seen_public = set()
    for name, comp in sorted(comps.items()):
        for rel in sorted(comp.files):
            if rel.endswith((".h", ".hpp")) and arch.is_public(comp, rel):
                path = (comp.path.relative_to(components) / rel).as_posix()
                seen_public.add(path)
                if path not in claimed and path not in unclaimed:
                    errors.append(f"public header {path} is not in the interface catalog")
    for h in sorted(set(unclaimed) - seen_public):
        errors.append(f"unclaimed header entry is stale (not a public header): {h}")
    for h in sorted(set(unclaimed) & claimed):
        errors.append(f"header is both claimed and listed as unclaimed: {h}")
    return errors


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="Check the interface catalog against headers, tests and the document.")
    ap.add_argument("--components", type=Path, default=FIRMWARE / "components")
    ap.add_argument("--catalog", type=Path, default=FIRMWARE / "architecture" / "interfaces.json")
    ap.add_argument("--doc", type=Path, default=ROOT / "hmi" / "docs" / "architecture" / "component-interfaces.md")
    ap.add_argument("--repo", type=Path, default=ROOT)
    args = ap.parse_args(argv)
    try:
        catalog = json.loads(args.catalog.read_text(encoding="utf-8"))
        text = args.doc.read_text(encoding="utf-8")
    except (OSError, json.JSONDecodeError) as exc:
        print(f"interface catalog configuration error: {exc}", file=sys.stderr)
        return 2
    extra = [FIRMWARE / "main"] if args.components == FIRMWARE / "components" else []
    errors = check(catalog, text, args.components, extra, args.repo)
    for e in errors:
        print(f"ERROR {e}")
    print(f"interface catalog: {len(catalog.get('interfaces', []))} interfaces, {len(errors)} errors")
    return 0 if not errors else 1


if __name__ == "__main__":
    sys.exit(main())
