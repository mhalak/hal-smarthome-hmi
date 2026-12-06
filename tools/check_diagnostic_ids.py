#!/usr/bin/env python3
"""Stable diagnostic ID catalog validator (#56).

Checks hmi/firmware/architecture/diagnostic_ids.json:
  * 24-bit IDs written as 0x + 6 hex digits; non-zero; high byte is an approved group, local code 1..0xFFFF;
  * local codes with bit 15 set are DTCs and the others checkpoints (the core derives the kind from the ID);
  * the owner name matches the group; IDs and names are unique; kind is checkpoint or dtc;
  * DTCs carry a severity, checkpoints do not; status is ACTIVE or RETIRED;
  * the bounded context schema has at most 4 fields of known types and at most 12 bytes;
  * the legacy source/code mapping targets existing DTCs of the matching group, is unique, and every pair exists in
    the diagnostics header (source and code values), so the mapping cannot drift;
  * with --previous (the catalog of the base branch) no ID may disappear or change kind, name, owner, group or
    context: retired IDs stay reserved forever and an ID is never reused.
Pure standard-library Python.
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CATALOG = ROOT / "hmi" / "firmware" / "architecture" / "diagnostic_ids.json"
HEADER = ROOT / "hmi" / "firmware" / "components" / "platform_services" / "diagnostics" / "include" / "diagnostics_manager.h"
ID_RE = re.compile(r"^0x[0-9A-F]{6}$")
NAME_RE = re.compile(r"^[A-Z][A-Z0-9_]*$")
FIELD_RE = re.compile(r"^[a-z][a-z0-9_]*$")
TYPE_BYTES = {"u8": 1, "bool": 1, "u16": 2, "u32": 4, "i32": 4}
KINDS = {"checkpoint", "dtc"}
STATUSES = {"ACTIVE", "RETIRED"}
SEVERITIES = {"INFO", "WARNING", "ERROR", "CRITICAL"}
MAX_FIELDS, MAX_CONTEXT_BYTES = 4, 12
DTC_BIT = 0x8000
STABLE_KEYS = ("kind", "name", "owner", "context")


def header_legacy(text: str) -> tuple[set[str], dict[str, int]]:
    """Source names and error-code values declared by the diagnostics header."""
    m = re.search(r"typedef enum \{([^}]*HMI_DIAG_SYSTEM[^}]*)\} hmi_diag_source_t", text)
    names = set(re.findall(r"HMI_DIAG_([A-Z]+)", m.group(1))) if m else set()
    codes = {n: int(v) for n, v in re.findall(r"HMI_DIAG_ERR_([A-Z_]+)=(\d+)", text)}
    return names, codes


def check(catalog: dict, header_text: str | None = None, previous: dict | None = None) -> list[str]:
    errors: list[str] = []
    groups = {str(k).upper(): v for k, v in catalog.get("groups", {}).items()}
    if catalog.get("version") != 1:
        errors.append("unsupported catalog version")
    for g in groups:
        if not re.match(r"^[0-9A-F]{2}$", g) or g == "00":
            errors.append(f"invalid group {g!r}")
    by_id: dict[str, dict] = {}
    names: set[str] = set()
    for e in catalog.get("entries", []):
        eid, name = e.get("id", ""), e.get("name", "")
        label = eid or name or "?"
        if not isinstance(eid, str) or not ID_RE.match(eid):
            errors.append(f"{label}: id must be 0x followed by 6 upper-case hex digits")
            continue
        value = int(eid, 16)
        group, local = f"{value >> 16:02X}", value & 0xFFFF
        if local == 0:
            errors.append(f"{eid}: local code 0 is reserved")
        if group not in groups:
            errors.append(f"{eid}: group {group} is not an approved group")
        elif e.get("owner") != groups[group]:
            errors.append(f"{eid}: owner {e.get('owner')!r} does not match group {group} ({groups[group]})")
        if eid in by_id:
            errors.append(f"{eid}: duplicate id")
        by_id[eid] = e
        if not NAME_RE.match(str(name)):
            errors.append(f"{eid}: invalid name {name!r}")
        elif name in names:
            errors.append(f"{eid}: duplicate name {name}")
        names.add(name)
        kind = e.get("kind")
        if kind not in KINDS:
            errors.append(f"{eid}: kind must be checkpoint or dtc")
        elif (local & DTC_BIT != 0) != (kind == "dtc"):
            errors.append(f"{eid}: local codes with bit 15 set are DTCs, the others checkpoints")
        if e.get("status") not in STATUSES:
            errors.append(f"{eid}: status must be ACTIVE or RETIRED")
        if not str(e.get("description", "")).strip():
            errors.append(f"{eid}: description is required")
        if kind == "dtc" and e.get("severity") not in SEVERITIES:
            errors.append(f"{eid}: a DTC needs severity INFO, WARNING, ERROR or CRITICAL")
        if kind == "checkpoint" and "severity" in e:
            errors.append(f"{eid}: a checkpoint has no severity")
        ctx = e.get("context")
        if not isinstance(ctx, list):
            errors.append(f"{eid}: context must be a list")
            continue
        total, seen = 0, set()
        if len(ctx) > MAX_FIELDS:
            errors.append(f"{eid}: more than {MAX_FIELDS} context fields")
        for f in ctx:
            fname, ftype = f.get("name", ""), f.get("type")
            if not FIELD_RE.match(str(fname)) or fname in seen:
                errors.append(f"{eid}: invalid or duplicate context field {fname!r}")
            seen.add(fname)
            if ftype not in TYPE_BYTES:
                errors.append(f"{eid}: context field {fname!r} has unknown type {ftype!r}")
            else:
                total += TYPE_BYTES[ftype]
        if total > MAX_CONTEXT_BYTES:
            errors.append(f"{eid}: context is {total} bytes, limit {MAX_CONTEXT_BYTES}")

    sources = catalog.get("legacy_sources", {})
    legacy_names, legacy_codes = header_legacy(header_text) if header_text is not None else (None, None)
    pairs: set[tuple[str, int]] = set()
    for m in catalog.get("legacy", []):
        src, code, eid = m.get("source"), m.get("code"), m.get("id")
        label = f"legacy {src}/{code}"
        if src not in sources:
            errors.append(f"{label}: unknown legacy source")
        if not isinstance(code, int) or isinstance(code, bool) or code < 1:
            errors.append(f"{label}: code must be a positive integer")
            continue
        if (src, code) in pairs:
            errors.append(f"{label}: duplicate mapping")
        pairs.add((src, code))
        target = by_id.get(eid)
        if target is None:
            errors.append(f"{label}: target {eid} is not in the catalog")
        else:
            if target.get("kind") != "dtc":
                errors.append(f"{label}: target {eid} is not a DTC")
            if src in sources and eid[2:4] != sources[src]:
                errors.append(f"{label}: target {eid} is not in group {sources[src]}")
        if legacy_names is not None:
            if src not in legacy_names:
                errors.append(f"{label}: source is not in the diagnostics header")
            if code not in legacy_codes.values():
                errors.append(f"{label}: code is not in the diagnostics header")
    targets = [m.get("id") for m in catalog.get("legacy", [])]
    for t in sorted({x for x in targets if targets.count(x) > 1}):
        errors.append(f"legacy mapping: {t} is the target of more than one pair")

    if previous is not None:
        now = {e.get("id"): e for e in catalog.get("entries", [])}
        for old in previous.get("entries", []):
            cur = now.get(old.get("id"))
            if cur is None:
                errors.append(f"{old.get('id')}: removed; retire the entry (status RETIRED) instead, IDs are never recycled")
                continue
            for k in STABLE_KEYS:
                if cur.get(k) != old.get(k):
                    errors.append(f"{old.get('id')}: {k} changed; an assigned ID is immutable")
            if old.get("status") == "RETIRED" and cur.get("status") != "RETIRED":
                errors.append(f"{old.get('id')}: a retired ID cannot be revived")
        old_names = {e.get("name"): e.get("id") for e in previous.get("entries", [])}
        for e in catalog.get("entries", []):
            n = e.get("name")
            if n in old_names and old_names[n] != e.get("id"):
                errors.append(f"{e.get('id')}: name {n} was already used by {old_names[n]}")
    return errors


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--catalog", type=Path, default=CATALOG)
    ap.add_argument("--header", type=Path, default=HEADER)
    ap.add_argument("--previous", type=Path, help="catalog of the base branch; enables the immutability check")
    args = ap.parse_args(argv)
    try:
        catalog = json.loads(args.catalog.read_text(encoding="utf-8"))
        header = args.header.read_text(encoding="utf-8")
        previous = json.loads(args.previous.read_text(encoding="utf-8")) if args.previous else None
    except (OSError, ValueError) as exc:
        print(f"diagnostic id catalog: cannot read input: {exc}", file=sys.stderr)
        return 2
    errors = check(catalog, header, previous)
    for e in errors:
        print(f"ERROR: {e}", file=sys.stderr)
    if errors:
        return 1
    print(f"diagnostic id catalog ok: {len(catalog['entries'])} entries, {len(catalog['legacy'])} legacy mappings")
    return 0


if __name__ == "__main__":
    sys.exit(main())
