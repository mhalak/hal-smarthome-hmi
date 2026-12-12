"""Diagnostic sampling cost checks."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

SYSTEM = Path(__file__).resolve().parents[2] / "firmware/components/platform_services/system_manager/private"

SOURCE = r"""
#include <assert.h>
#include "sampling_cost.h"
int main(void){
    sampling_cost_t cost={0};
    assert(!cost.count);
    sampling_cost_add(&cost,UINT32_MAX-7u,2);
    assert(cost.count==1 && cost.total==10 && cost.peak==10 && cost.at==2);
    sampling_cost_add(&cost,2000000u,2000000u);
    assert(cost.count==2 && cost.total==10 && cost.at==2);
    sampling_cost_add(&cost,4000000u,4000020u);
    assert(cost.count==3 && cost.total==30 && cost.peak==20 && cost.at==4000020u);
    return 0;
}
"""


class EnergyTests(unittest.TestCase):
    def test_sampling_cost(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            test = path / "test.c"
            test.write_text(SOURCE)
            exe = path / ("test.exe" if os.name == "nt" else "test")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic", "-O1", "-UNDEBUG",
                "-I", str(SYSTEM), str(test), "-lm", "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
