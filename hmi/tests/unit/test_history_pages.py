"""Crash and write-amplification tests for the Energy history worker."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

UNIT = Path(__file__).parent
COMP = UNIT.parents[1] / "firmware/components"


class HistoryPageTests(unittest.TestCase):
    def test_checkpoint_cost_and_recovery(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "pages.exe"
            bsp = COMP / "bsp/storage"
            subprocess.run([
                *shlex.split(os.environ.get("CC", "cc")), "-std=c11",
                "-Wall", "-Wextra", "-Werror", "-UNDEBUG",
                "-I", str(COMP / "platform_services/system_manager/private"),
                "-I", str(COMP / "application/energy"), "-I", str(bsp),
                str(UNIT / "history_pages.c"), str(bsp / "storage_port.c"),
                "-lm", "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True, timeout=30)


if __name__ == "__main__":
    unittest.main()
