#!/usr/bin/env python3
"""Architecture dependency enforcement for the HMI firmware (#75).

Reads the ACTUAL ESP-IDF component CMake requirements and the project's #include edges and compares them with
the approved V4 rules (hmi/firmware/architecture/rules.json). Transitional edges that exist today are listed
with a reason in hmi/firmware/architecture/baseline.json: a new forbidden edge fails, a baselined edge is only
reported, and a baseline entry whose edge no longer exists fails too ("remove it"), so the baseline can only shrink.

Checks (violation kinds):
  forbidden-require      a REQUIRES / PRIV_REQUIRES edge that a rule forbids
  forbidden-include      an #include that resolves to a forbidden project component or vendor component
  undeclared-dependency  an #include of another project component that is not a declared (or public-transitive) requirement
  private-header         an #include of another component's header that is not in that component's public INCLUDE_DIRS

Composition roots (rules.json "composition_roots") are exempt from the forbidden rules only; they must still declare
what they use. Pure standard-library Python, no firmware build, no network.
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT / "hmi" / "firmware"
SOURCE_SUFFIXES = {".c", ".cpp", ".cc", ".h", ".hpp"}
KEYWORDS = {"SRCS", "SRC_DIRS", "EXCLUDE_SRCS", "INCLUDE_DIRS", "PRIV_INCLUDE_DIRS", "REQUIRES", "PRIV_REQUIRES", "REQUIRED_IDF_TARGETS",
            "EMBED_FILES", "EMBED_TXTFILES", "KCONFIG", "KCONFIG_PROJBUILD", "LDFRAGMENTS", "WHOLE_ARCHIVE"}
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*([<"])([^>"]+)[>"]', re.M)


class RuleError(Exception):
    """The rules or the baseline are malformed; this is a configuration error, not an architecture violation."""


@dataclass(frozen=True)
class Violation:
    kind: str
    source: str
    target: str
    detail: str
    reason: str = ""

    @property
    def id(self) -> str:
        return f"{self.kind}|{self.source}|{self.target}|{self.detail}"


@dataclass
class Result:
    components: list[str] = field(default_factory=list)
    new: list[Violation] = field(default_factory=list)
    baselined: list[Violation] = field(default_factory=list)
    stale: list[str] = field(default_factory=list)

    @property
    def ok(self) -> bool:
        return not self.new and not self.stale


@dataclass
class Component:
    name: str
    path: Path
    requires: list[str] = field(default_factory=list)
    priv_requires: list[str] = field(default_factory=list)
    include_dirs: list[str] = field(default_factory=list)
    priv_include_dirs: list[str] = field(default_factory=list)
    files: dict[str, str] = field(default_factory=dict)       # relative path -> text (sources and headers)


def parse_register(text: str) -> dict[str, list[str]]:
    """Conservative literal dependency/include policy; source-list variables are allowed."""
    text = re.sub(r"#[^\n]*", "", text)
    calls = list(re.finditer(r"\bidf_component_register\s*\(", text, re.I))
    if not calls:
        return {}
    if len(calls) != 1:
        raise RuleError("exactly one literal idf_component_register call is required")
    if re.search(r"\b(target_link_libraries|target_include_directories|include_directories|link_libraries|add_dependencies|include|cmake_language|add_subdirectory|set_property|set_target_properties)\s*\(", text, re.I):
        raise RuleError("indirect CMake dependency/include mutation is unsupported")
    open_at = calls[0].end() - 1
    depth, i = 0, open_at
    while i < len(text):
        depth += text[i] == "("
        depth -= text[i] == ")"
        i += 1
        if depth == 0:
            break
    if depth != 0:
        raise RuleError("unterminated idf_component_register call")
    body = text[open_at + 1:i - 1]
    out: dict[str, list[str]] = {}
    current = None
    for tok in re.findall(r'"[^"]*"|\S+', body):
        word = tok.strip('"')
        if tok == word and word in KEYWORDS:
            current = word
            out.setdefault(current, [])
        elif current in {"REQUIRES", "PRIV_REQUIRES", "INCLUDE_DIRS", "PRIV_INCLUDE_DIRS"}:
            values = word.split(";")
            if any(not re.fullmatch(r"[A-Za-z0-9_+./-]+", v) for v in values):
                raise RuleError(f"{current} must contain literal entries, got {word!r}")
            if current.endswith("INCLUDE_DIRS") and any(v.startswith("/") or ".." in v.split("/") for v in values):
                raise RuleError(f"{current} must stay within its component")
            out[current].extend(values)
        elif current is not None and not word.startswith("${"):
            out[current].append(word)
    return out


def discover(dirs: list[Path]) -> dict[str, Component]:
    found: dict[str, Component] = {}
    for base in dirs:
        candidates = [base] if (base / "CMakeLists.txt").is_file() else []
        candidates += sorted(p.parent for p in base.rglob("CMakeLists.txt"))
        for comp_dir in candidates:
            cmake = comp_dir / "CMakeLists.txt"
            reg = parse_register(cmake.read_text(encoding="utf-8"))
            if not reg and "idf_component_register" not in cmake.read_text(encoding="utf-8"):
                continue
            comp = Component(comp_dir.name, comp_dir, reg.get("REQUIRES", []), reg.get("PRIV_REQUIRES", []),
                             reg.get("INCLUDE_DIRS", []), reg.get("PRIV_INCLUDE_DIRS", []))
            for f in sorted(comp_dir.rglob("*")):
                if f.is_file() and f.suffix in SOURCE_SUFFIXES:
                    comp.files[f.relative_to(comp_dir).as_posix()] = f.read_text(encoding="utf-8", errors="replace")
            found[comp.name] = comp
    return found


def norm_dir(d: str) -> str:
    d = d.replace("\\", "/").strip("/")
    return "" if d in ("", ".") else d


def is_public(comp: Component, rel: str) -> bool:
    for d in comp.include_dirs:
        d = norm_dir(d)
        if d == "" or rel.startswith(d + "/"):
            return True
    return False


def expand_targets(rules: dict, targets: list[str]) -> set[str]:
    out: set[str] = set()
    for t in targets:
        if t.startswith("group:"):
            group = t[len("group:"):]
            if group not in rules.get("groups", {}):
                raise RuleError(f"unknown group in rules: {t}")
            out.update(rules["groups"][group])
        else:
            out.add(t)
    return out


def public_closure(comps: dict[str, Component], name: str) -> set[str]:
    """Everything the component may include: its own declared requirements plus their public REQUIRES, transitively."""
    declared = set(comps[name].requires) | set(comps[name].priv_requires)
    seen: set[str] = set()
    stack = list(declared)
    while stack:
        n = stack.pop()
        if n in seen:
            continue
        seen.add(n)
        if n in comps:
            stack.extend(comps[n].requires)
    return seen


def resolve(comps: dict[str, Component], source: Component, include: str, closure: set[str], *, including_file: str | None = None):
    """(component name, relative path) of the project header an include names, or None. Own files win."""
    inc = include.replace("\\", "/")
    if including_file and "/" in inc:
        # Quoted includes search the including file's directory first.
        target = (source.path / including_file).parent.joinpath(inc).resolve()
        for owner in comps.values():
            root = owner.path.resolve()
            if target.is_relative_to(root):
                relative = target.relative_to(root).as_posix()
                if relative in owner.files:
                    return owner.name, relative
    base = inc.rsplit("/", 1)[-1]
    def matches(rel: str) -> bool:
        return rel == inc or rel.endswith("/" + inc) or (rel.rsplit("/", 1)[-1] == base and "/" not in inc)
    for rel in sorted(source.files):
        if rel.endswith((".h", ".hpp")) and matches(rel):
            return source.name, rel
    options = []
    for name in sorted(comps):
        if name == source.name:
            continue
        for rel in sorted(comps[name].files):
            if rel.endswith((".h", ".hpp")) and matches(rel):
                options.append((name, rel))
    if not options:
        return None
    declared = [o for o in options if o[0] in closure]
    return (declared or options)[0]


def check(components_dir: Path, rules: dict, baseline: dict, extra_dirs: list[Path] = ()) -> Result:
    comps = discover([Path(components_dir)] + [Path(d) for d in extra_dirs])
    roots = set(rules.get("composition_roots", []))
    vendor = [(re.compile(v["pattern"]), v["component"]) for v in rules.get("vendor_headers", [])]
    forbidden: dict[str, set[str]] = {}
    for rule in rules.get("forbidden", []):
        if not rule.get("reason") or not rule.get("ref"):
            raise RuleError(f"forbidden rule from {rule.get('from')} needs a reason and a ref")
        sources = list(comps) if rule["from"] == "*" else [rule["from"]]
        if rule["from"] != "*" and rule["from"] not in comps:
            raise RuleError(f"rule names a component that does not exist: {rule['from']}")
        targets = expand_targets(rules, rule["to"])
        for s in sources:
            forbidden.setdefault(s, set()).update(targets)

    found: dict[str, Violation] = {}
    def add(v: Violation) -> None:
        found.setdefault(v.id, v)

    for name, comp in sorted(comps.items()):
        bad = set() if name in roots else forbidden.get(name, set())
        for req in sorted(set(comp.requires + comp.priv_requires)):
            if req in bad:
                add(Violation("forbidden-require", name, req, "CMakeLists.txt"))
        closure = public_closure(comps, name)
        for rel in sorted(comp.files):
            for kind, include in INCLUDE_RE.findall(comp.files[rel]):
                if kind == "<" and "/" not in include and not include.endswith(".h"):
                    continue                                   # C++ standard library headers
                hit = resolve(comps, comp, include, closure,
                              including_file=rel if kind == '"' else None)
                vend = next((c for pat, c in vendor if pat.search(include)), None)
                if hit and hit[0] != name:
                    other, other_rel = hit
                    if other in bad:
                        add(Violation("forbidden-include", name, other, include))
                    if other not in closure:
                        add(Violation("undeclared-dependency", name, other, include))
                    if not is_public(comps[other], other_rel):
                        add(Violation("private-header", name, other, include))
                elif not hit and vend and vend in bad:
                    add(Violation("forbidden-include", name, vend, include))

    entries = baseline.get("entries", [])
    seen_ids: set[str] = set()
    for e in entries:
        if not e.get("id") or not str(e.get("reason", "")).strip():
            raise RuleError(f"baseline entry needs an id and a reason: {e}")
        if e["id"] in seen_ids:
            raise RuleError(f"duplicate baseline entry: {e['id']}")
        seen_ids.add(e["id"])
    reasons = {e["id"]: e["reason"] for e in entries}
    result = Result(components=sorted(comps))
    for vid, v in sorted(found.items()):
        if vid in reasons:
            result.baselined.append(Violation(v.kind, v.source, v.target, v.detail, reasons[vid]))
        else:
            result.new.append(v)
    result.stale = sorted(i for i in seen_ids if i not in found)
    return result


def require_clean_repository_baseline(baseline: dict) -> None:
    # Production policy: the reviewed baseline is empty. A new exception must
    # change this policy explicitly, not merely add a suppressing JSON entry.
    if baseline.get("entries"):
        raise RuleError("repository architecture baseline is empty; new exceptions require explicit policy review")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--components", type=Path, default=FIRMWARE / "components")
    ap.add_argument("--extra", type=Path, action="append", default=None, help="additional component directories (default: firmware/main)")
    ap.add_argument("--rules", type=Path, default=FIRMWARE / "architecture" / "rules.json")
    ap.add_argument("--baseline", type=Path, default=FIRMWARE / "architecture" / "baseline.json")
    ap.add_argument("--report", action="store_true", help="also list the baselined (transitional) edges")
    args = ap.parse_args(argv)
    extra = args.extra if args.extra is not None else ([FIRMWARE / "main"] if args.components == FIRMWARE / "components" else [])
    try:
        rules = json.loads(args.rules.read_text(encoding="utf-8"))
        baseline = json.loads(args.baseline.read_text(encoding="utf-8"))
        if args.components.resolve() == (FIRMWARE / "components").resolve():
            require_clean_repository_baseline(baseline)
        result = check(args.components, rules, baseline, extra)
    except (RuleError, OSError, json.JSONDecodeError) as exc:
        print(f"architecture check configuration error: {exc}", file=sys.stderr)
        return 2
    for v in result.new:
        print(f"NEW  {v.kind}: {v.source} -> {v.target} ({v.detail})")
    for i in result.stale:
        print(f"STALE baseline entry no longer occurs, remove it: {i}")
    if args.report:
        for v in result.baselined:
            print(f"BASELINED {v.kind}: {v.source} -> {v.target} ({v.detail}): {v.reason}")
    print(f"architecture check: {len(result.components)} components, {len(result.new)} new, {len(result.baselined)} baselined, {len(result.stale)} stale")
    return 0 if result.ok else 1


if __name__ == "__main__":
    sys.exit(main())
