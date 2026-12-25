# Host-test code coverage

The Code coverage workflow uses the HMI test suites on every PR
and main push. It publishes a job summary and a downloadable coverage-report
artifact (machine-readable JSON/XML, native text, and unmeasured file list).
The workflow fails if line/statement coverage is below **90%** in any measured
scope (instrumented C/C++ and Python). Missing or invalid measurements fail; percentages are compared without
rounding. Branch and function coverage remain diagnostic metrics. The coverage
job must be a required status check on main to enforce this at merge time.

## Reproduce locally

Prerequisites: Python 3.11+, matching GCC/G++/gcov.
From the repository root:

```sh
python -m pip install -r requirements-coverage.txt
python tools/measure_coverage.py --output build/coverage-local
```

Use a fresh output directory for each run to prevent stale counters. No firmware
is flashed or hardware accessed.

## Metric boundaries

- **C/C++:** GCC instruments the actual host test compiler commands. Per-invocation
  profile directories preserve notes/counters when tests clean their temporary
  executables. gcovr merges counts across suites for repository firmware paths,
  excluding tests and third-party code. Line, branch and function metrics are
  reported by component. Branch counts include compiler-generated paths.
  Files not compiled by host tests are listed separately, not included in the
  denominator or claimed covered; target-only code requires device tests.
- **Python:** Coverage.py collects executed statements and branch arcs across
  the Python suite and child Python processes, limited to product/build tools
  and HMI Python sources. The coverage collection tools themselves are excluded.
  The line percentage is covered executable statements / total statements;
  the native Coverage.py report combines statements and branches.

Use the uncovered-line reports to prioritize additional tests. Physical
validation and production/bench firmware builds remain independent.
