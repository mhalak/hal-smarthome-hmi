#!/usr/bin/env python3
"""Add GCC coverage instrumentation without losing profiles to test temp cleanup."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in {"gcc", "g++"}:
        raise SystemExit("usage: coverage_compiler.py gcc|g++ [compiler arguments]")
    root = Path(os.environ["HMI_COVERAGE_PROFILE_DIR"]).resolve(strict=True)
    # Each invocation is isolated: identical source basenames and test executable
    # names cannot overwrite another translation unit's notes or counters.
    directory = tempfile.mkdtemp(prefix="compile-", dir=root)
    return subprocess.call(
        [sys.argv[1], "--coverage", "-fprofile-abs-path",
         "-dumpdir", directory + os.sep, *sys.argv[2:]]
    )


if __name__ == "__main__":
    raise SystemExit(main())
