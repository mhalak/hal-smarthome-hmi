"""Coverage collection must survive the temporary executable directory."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[3]


@unittest.skipUnless(shutil.which("gcc"), "GCC required for coverage instrumentation")
class CoverageCompilerTests(unittest.TestCase):
    def test_profiles_survive_cleanup_and_do_not_collide(self):
        with tempfile.TemporaryDirectory() as tmp:
            profiles = Path(tmp)
            env = dict(os.environ, HMI_COVERAGE_PROFILE_DIR=tmp)
            for _ in range(2):
                with tempfile.TemporaryDirectory() as scratch:
                    source = Path(scratch) / "test.c"
                    exe = Path(scratch) / "test"
                    source.write_text("int main(void) { return 0; }\n", encoding="utf-8")
                    subprocess.run([sys.executable, str(ROOT / "tools/coverage_compiler.py"),
                                    "gcc", str(source), "-o", str(exe)], env=env, check=True)
                    subprocess.run([str(exe)], check=True)
            self.assertEqual(len(list(profiles.rglob("*.gcno"))), 2)
            self.assertEqual(len(list(profiles.rglob("*.gcda"))), 2)
