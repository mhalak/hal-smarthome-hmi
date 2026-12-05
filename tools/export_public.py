#!/usr/bin/env python3
"""Build the public tree from a clean checkout and fail on private content (#116). Never pushes, publishes or changes a
repository's visibility: it only writes a directory.

Steps: take the TRACKED files of the checkout, leave out the private site profile (`site/`), scan what remains and, only
when the scan is clean, write the tree plus a `.gitignore` that ignores `/site/`.

Forbidden content is derived at export time from the private profile, so this tool and its rules in the public tree never
contain a real name: zone ids, zone names (6+ characters), entity ids, the profile name, a fingerprint of the artwork and
the hash of every profile file. Terms that the public `examples/site` profile also uses are not forbidden. Extra terms go
into `site/export-forbidden.txt` (one per line, `warn:` prefix = warning only); `site/export-allow.txt` lists derived terms
to ignore. A generic scan adds private keys, credential-like assignments, private IP addresses, `.local` hostnames and
personal e-mail addresses. Findings never print the private text itself."""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
from pathlib import Path

PRIVATE_PREFIXES = ("site/",)
# The scanner's own tests contain deliberately fake secrets, hosts and addresses; the profile-derived terms still apply.
GENERIC_SCAN_EXEMPT = {"hmi/tests/unit/test_export_public.py"}
LICENSE_NAMES = {"LICENSE", "LICENSE.md", "LICENSE.txt", "COPYING"}
MIN_NAME = 6
FINGERPRINT = 100
ENTITY = re.compile(r"(?<![\w.])(?:climate|sensor|binary_sensor|switch|light|cover|fan)\.[a-z0-9_]+")
PRIVATE_KEY = re.compile(r"-----BEGIN [A-Z ]*PRIVATE KEY-----")
CREDENTIAL = re.compile(r"""(?i)\b(?:password|passwd|secret|token|api[_-]?key)\b\s*[:=]\s*["']([^"'\s<>{}$]{8,})["']""")
PLACEHOLDER = re.compile(r"(?i)placeholder|changeme|example|redacted|your|dummy|sample|test|xxx|\*\*\*")
PRIVATE_IP = re.compile(r"\b(?:10\.\d{1,3}\.\d{1,3}\.\d{1,3}|192\.168\.\d{1,3}\.\d{1,3}|172\.(?:1[6-9]|2\d|3[01])\.\d{1,3}\.\d{1,3})\b")
LOCAL_HOST = re.compile(r"\b[A-Za-z0-9-]+\.local\b")
EMAIL = re.compile(r"[A-Za-z0-9._%+-]+@([A-Za-z0-9.-]+\.[A-Za-z]{2,})")
PLACEHOLDER_HOSTS = {"broker.local", "example.local", "host.local", "localhost.local"}
PUBLIC_MAIL_DOMAINS = {"example.com", "example.org", "example.net", "example.invalid", "users.noreply.github.com"}


class ExportError(Exception):
    pass


class Finding:
    def __init__(self, kind, file, rule, detail=""):
        self.kind, self.file, self.rule, self.detail = kind, file, rule, detail


class Report:
    def __init__(self):
        self.findings, self.excluded, self.included = [], [], []

    def errors(self):
        return [f for f in self.findings if f.kind == "error"]

    def add(self, kind, file, rule, detail=""):
        self.findings.append(Finding(kind, file, rule, detail))


def format_report(report):
    lines = ["excluded (private): %d files, included: %d files" % (len(report.excluded), len(report.included))]
    for f in report.findings:
        where = f.file + (":" + f.detail if f.detail.startswith("line") is False and f.detail else "")
        lines.append("%s: %s%s [%s]" % (f.kind.upper(), f.file or "(tree)", (" " + f.detail) if f.detail else "", f.rule))
    lines.append("%d error(s), %d warning(s)" % (len(report.errors()), len(report.findings) - len(report.errors())))
    return "\n".join(lines)


def _git(root, *args):
    return subprocess.run(["git", *args], cwd=root, check=True, capture_output=True).stdout


def _tracked(root):
    out = _git(root, "ls-files", "-z", "--stage").decode("utf-8")
    files = []
    for entry in filter(None, out.split("\0")):
        meta, path = entry.split("\t", 1)
        files.append((path, meta.split()[0]))
    return files


def _text(data):
    if b"\0" in data[:8192]:
        return None
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError:
        return None


def _token(term, flags=0):
    return re.compile(r"(?<![A-Za-z0-9])" + re.escape(term) + r"(?![A-Za-z0-9])", flags)


def _read_terms(path):
    """(plain terms, warning terms) from a terms file; blank lines and # comments are ignored."""
    hard, warn = [], []
    if path and Path(path).is_file():
        for line in Path(path).read_text(encoding="utf-8").splitlines():
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            (warn if line.startswith("warn:") else hard).append(line[5:].strip() if line.startswith("warn:") else line)
    return hard, warn


def _profile_terms(root, report):
    """Rules derived from the private profile: list of (rule, compiled pattern, label)."""
    site = Path(root) / "site"
    rules, allow = [], set()
    if not site.is_dir():
        return rules, set(), set()
    allow = set(_read_terms(site / "export-allow.txt")[0])
    example_ids, example_names, example_entities = set(), set(), set()
    ez = Path(root) / "examples/site/floorplans/zones.json"
    if ez.is_file():
        for floor in json.loads(ez.read_text(encoding="utf-8")).values():
            for z in floor.get("zones", []):
                example_ids.add(z["id"]); example_names.add(z["name"])
    ed = Path(root) / "examples/site/dashboards"
    if ed.is_dir():
        for f in ed.glob("*.yaml"):
            example_entities.update(ENTITY.findall(f.read_text(encoding="utf-8")))
    ids, names, entities, name = set(), set(), set(), None
    zp = site / "floorplans/zones.json"
    if zp.is_file():
        for floor in json.loads(zp.read_text(encoding="utf-8")).values():
            for z in floor.get("zones", []):
                ids.add(z["id"])
                if len(z["name"]) >= MIN_NAME:
                    names.add(z["name"])
    for f in (site / "dashboards").glob("*.yaml") if (site / "dashboards").is_dir() else []:
        entities.update(ENTITY.findall(f.read_text(encoding="utf-8")))
    pj = site / "profile.json"
    if pj.is_file():
        name = json.loads(pj.read_text(encoding="utf-8")).get("name")
    for rule, terms, shared in (("profile zone id", ids, example_ids), ("profile zone name", names, example_names),
                                ("profile entity id", entities, example_entities)):
        for t in sorted(terms - shared - allow):
            rules.append((rule, _token(t)))
    if isinstance(name, str) and name and name != "example" and name not in allow:
        rules.append(("profile name", _token(name)))
    fingerprints = set()
    hp = site / "overview/house.json"
    if hp.is_file():
        image = json.loads(hp.read_text(encoding="utf-8")).get("image", "")
        payload = image.split(",", 1)[-1]
        if len(payload) >= FINGERPRINT:
            fingerprints.add(payload[:FINGERPRINT])
    hashes = {hashlib.sha256(p.read_bytes()).hexdigest() for p in site.rglob("*") if p.is_file() and p.stat().st_size > 0}
    return rules, fingerprints, hashes


def _scan(rel, data, rules, fingerprints, hashes, listed, report):
    generic = rel not in GENERIC_SCAN_EXEMPT
    if hashlib.sha256(data).hexdigest() in hashes and data:
        report.add("error", rel, "copy of a profile file")
    text = _text(data)
    if text is None:
        return
    for fp in fingerprints:
        if fp in text:
            report.add("error", rel, "profile artwork")
    lines = text.splitlines()
    for number, line in enumerate(lines, 1):
        for rule, pattern in rules:
            if pattern.search(line):
                report.add("error", rel, rule, "line %d" % number)
        for kind, pattern in listed:
            if pattern.search(line):
                report.add("error" if kind == "error" else "warning", rel, "listed term", "line %d" % number)
        if generic and PRIVATE_KEY.search(line):
            report.add("error", rel, "private key", "line %d" % number)
        for m in (CREDENTIAL.finditer(line) if generic else ()):
            if not PLACEHOLDER.search(m.group(1)):
                report.add("error", rel, "credential-like assignment", "line %d" % number)
        if generic and PRIVATE_IP.search(line):
            report.add("error", rel, "private IP address", "line %d" % number)
        if generic and any(h.lower() not in PLACEHOLDER_HOSTS for h in LOCAL_HOST.findall(line)):
            report.add("error", rel, "local hostname", "line %d" % number)
        for m in (EMAIL.finditer(line) if generic else ()):
            local = m.group(0).split("@", 1)[0]
            if local != "noreply" and m.group(1).lower() not in PUBLIC_MAIL_DOMAINS:
                report.add("error", rel, "e-mail address", "line %d" % number)


def _rename_pairs(renames):
    pairs = []
    for old, new in renames:
        if not old or not new or old == new:
            raise ExportError("invalid rename: %r -> %r" % (old, new))
        pairs += [(old, new), (old.upper(), new.upper())]
    return list(dict.fromkeys(pairs))


def _apply(text, pairs):
    for old, new in pairs:
        text = text.replace(old, new)
    return text


def _apply_bytes(data, pairs):
    text = _text(data)
    return data if text is None else _apply(text, pairs).encode("utf-8")


def export(root, out, allow_dirty=False, check_only=False, extra_terms_file=None, renames=()):
    root = Path(root)
    if not check_only:
        if out is None:
            raise ExportError("an output directory is required unless --check-only")
        out = Path(out)
        if out.exists() and (not out.is_dir() or any(out.iterdir())):
            raise ExportError("output directory must be new or empty: %s" % out)
    if not allow_dirty and _git(root, "status", "--porcelain", "--untracked-files=no").strip():
        raise ExportError("the working tree has uncommitted changes (the export must equal a commit); commit or use --allow-dirty")
    report = Report()
    files = _tracked(root)
    rules, fingerprints, hashes = _profile_terms(root, report)
    hard, warn = _read_terms(root / "site/export-forbidden.txt")
    if extra_terms_file:
        h2, w2 = _read_terms(extra_terms_file)
        hard, warn = hard + h2, warn + w2
    listed = [("error", _token(t, re.I)) for t in hard] + [("warning", _token(t, re.I)) for t in warn]
    payload = []
    for path, mode in files:
        if path.startswith(PRIVATE_PREFIXES):
            report.excluded.append(path)
            continue
        if mode == "120000":
            report.add("error", path, "symlink")
            continue
        data = (root / path).read_bytes()
        report.included.append(path)
        payload.append((path, mode, data))
        _scan(path, data, rules, fingerprints, hashes, listed, report)
    if not any(Path(p).name in LICENSE_NAMES for p in report.included):
        report.add("warning", "", "no LICENSE file")
    if report.errors() or check_only:
        return report
    pairs = _rename_pairs(renames)
    if pairs:
        payload = [(_apply(path, pairs), mode, _apply_bytes(data, pairs)) for path, mode, data in payload]
        names = [p for p, _, _ in payload]
        if len(set(names)) != len(names):
            raise ExportError("the rename makes two paths collide")
        report.included = names
    for path, mode, data in payload:
        target = out / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
        if mode == "100755":
            target.chmod(0o755)
    ignore = out / ".gitignore"
    base = ignore.read_text(encoding="utf-8") if ignore.exists() else ""
    if base and not base.endswith("\n"):
        base += "\n"
    ignore.write_text(base + "# Private site profile (see examples/site/README.md)\n/site/\n", encoding="utf-8")
    if ".gitignore" not in report.included:
        report.included.append(".gitignore")
    return report


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--out", help="new or empty output directory")
    ap.add_argument("--check-only", action="store_true", help="scan only, write nothing")
    ap.add_argument("--allow-dirty", action="store_true", help="export a working tree with uncommitted changes (never for a release)")
    ap.add_argument("--rename", action="append", default=[], metavar="OLD=NEW", help="one-time identifier rename for contents and paths (upper case variant is added automatically)")
    ap.add_argument("--forbid-file", help="extra forbidden terms file kept outside the repository")
    args = ap.parse_args(argv)
    try:
        report = export(Path(__file__).resolve().parents[1], args.out, args.allow_dirty, args.check_only, args.forbid_file, [tuple(r.split('=', 1)) for r in args.rename])
    except ExportError as e:
        print("export_public: %s" % e, file=sys.stderr)
        return 2
    print(format_report(report))
    return 1 if report.errors() else 0


if __name__ == "__main__":
    sys.exit(main())
