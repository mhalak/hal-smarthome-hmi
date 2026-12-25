#!/usr/bin/env python3
"""Run the existing host suites under coverage and write reviewable reports."""
import argparse
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
METRICS = ("line", "branch", "function")
MIN_LINE_PERCENT = 90


def run(args, env=None):
    subprocess.run(args, cwd=ROOT, env=env, check=True)


def percentage(covered, total):
    return f"{100 * covered / total:.2f}%" if total else "N/A"


def metrics_row(name, counts):
    return "| " + " | ".join([name] + [
        percentage(*counts[m]) + f" ({counts[m][0]}/{counts[m][1]})"
        for m in METRICS
    ]) + " |"


def native_counts(files):
    return {m: (sum(f[f"{m}_covered"] for f in files),
                sum(f[f"{m}_total"] for f in files)) for m in METRICS}


def check_line_threshold(scopes):
    """Fail each scope independently, without rounding or missing denominators."""
    failures = []
    for name, (covered, total) in scopes.items():
        if not 0 <= covered <= total or not total or 100 * covered < MIN_LINE_PERCENT * total:
            failures.append(f"{name}: {percentage(covered, total)} ({covered}/{total}) "
                            f"does not meet {MIN_LINE_PERCENT}% line coverage")
    return failures


def summary(output):
    native = json.loads((output / "native-summary.json").read_text())
    python = json.loads((output / "python.json").read_text())["totals"]
    files = native["files"]
    if not files or not native["line_total"] or not python["num_statements"]:
        raise RuntimeError("Missing native or Python coverage")
    rows = ["## Host-test code coverage", "",
            "| Scope | Lines | Branches | Functions |",
            "| --- | ---: | ---: | ---: |",
            metrics_row("HMI C/C++ (instrumented host sources)", native_counts(files)),
            metrics_row("Python product/build tools", {
                "line": (python["covered_lines"], python["num_statements"]),
                "branch": (python["covered_branches"], python["num_branches"]),
                "function": (0, 0),
            })]
    scopes = {
        "HMI C/C++": native_counts(files)["line"],
        "Python": (python["covered_lines"], python["num_statements"]),
    }
    failures = check_line_threshold(scopes)
    rows += ["", f"### Merge gate: {MIN_LINE_PERCENT}% line/statement coverage per scope",
             "", "FAIL" if failures else "PASS", *[f"- {failure}" for failure in failures]]
    rows += ["", "### Native coverage by component", "",
             "| Component | Lines | Branches | Functions |",
             "| --- | ---: | ---: | ---: |"]
    groups = {}
    for file in files:
        parts = Path(file["filename"]).parts
        group = parts[3] if len(parts) > 3 and parts[2] == "components" else "other"
        groups.setdefault(group, []).append(file)
    for group, items in sorted(groups.items()):
        rows.append(metrics_row(group, native_counts(items)))
    # No denominator is invented for target-only files that did not compile.
    measured = {f["filename"] for f in files}
    all_sources = {p.relative_to(ROOT).as_posix()
                   for p in (ROOT / "hmi/firmware").rglob("*")
                   if p.is_file() and p.suffix in {".c", ".cpp", ".cc", ".cxx"}
                   and "build" not in p.parts and "managed_components" not in p.parts}
    missing = sorted(all_sources - measured)
    rows += ["", f"Native implementation files not instrumented: {len(missing)}.",
             "These are not counted as covered or included in the host denominator.",
             "Includes target-only implementation and inactive placeholders; no device coverage claimed.",
             "Python coverage counts executable statements and branches, not functions.", ""]
    (output / "native-unmeasured.txt").write_text("\n".join(missing) + "\n")
    (output / "summary.md").write_text("\n".join(rows) + "\n")
    print("\n".join(rows), flush=True)
    return failures


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=ROOT / "build/coverage")
    output = parser.parse_args().output.resolve()
    if output.exists() and any(output.iterdir()):
        parser.error("output directory must be empty; use a fresh directory")
    output.mkdir(parents=True, exist_ok=True)
    profiles = output / "native-profiles"
    profiles.mkdir()
    env = os.environ.copy()
    env.update(COVERAGE_FILE=str(output / ".coverage"),
               HMI_COVERAGE_PROFILE_DIR=str(profiles),
               CC=shlex.join([sys.executable, str(ROOT / "tools/coverage_compiler.py"), "gcc"]),
               CXX=shlex.join([sys.executable, str(ROOT / "tools/coverage_compiler.py"), "g++"]))
    coverage = [sys.executable, "-m", "coverage"]
    run(coverage + ["run", "-m", "unittest", "discover", "-s", "hmi/tests/unit", "-v"], env)
    # The same executable validators used in HMI CI are part of the Python
    # scope; count their actual execution and fail if validation fails.
    for validator in ("validate_hmi.py", "check_architecture.py",
                      "check_interface_catalog.py", "energy_contract.py"):
        run(coverage + ["run", "tools/" + validator], env)
    run(coverage + ["combine"], env)
    run(coverage + ["report"], env)
    run(coverage + ["json", "-o", str(output / "python.json")], env)
    run(coverage + ["xml", "-o", str(output / "python.xml")], env)
    run([sys.executable, "-m", "gcovr", "--root", str(ROOT),
         "--filter", "hmi/firmware/", "--json-summary", str(output / "native-summary.json"),
         "--cobertura", str(output / "native.xml"), "--txt", str(output / "native.txt"),
         str(profiles)])
    failures = summary(output)
    if failures:
        raise SystemExit("Coverage merge gate failed:\n" + "\n".join(failures))


if __name__ == "__main__":
    main()
