"""Exercise the actual MQTT event handlers with a synthetic route list."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest


class CabinetOutput(unittest.TestCase):
    def test_scoped_subscription_and_guarded_dispatch(self):
        unit = Path(__file__).parent
        com = unit.parents[1] / "firmware/components/communication"
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "output.exe"
            subprocess.run(shlex.split(os.environ.get("CC","cc")) + [
                "-std=c11","-Wall","-Wextra","-Werror","-I",str(com/"include"),
                "-I",str(com/"esp"),"-I",str(unit/"communication"),
                str(unit/"communication/cabinet_output.c"),"-o",str(out)],check=True)
            subprocess.run([out],check=True)
