"""Compile the portable Cabinet owner with the real registry and v1 wire fixture."""
import json
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
COMP = ROOT / "hmi/firmware/components"


class CabinetGmrTest(unittest.TestCase):
    def test_roundtrip(self):
        fixture = json.loads((ROOT / "shared/fixtures/cabinet/gmr_v1.json").read_text())
        plan = json.loads((ROOT / "shared/config/hmi_modbus_register_map.v1.json").read_text())
        groups = next(b["groups"] for b in plan["blocks"] if b["id"] == "cabinet")
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            data = "static const uint16_t example_view[] = {%s};\n" % ",".join(
                map(str, fixture["fc03"]["response_words"]))
            data += "static const uint16_t example_feedback[] = {%s};\n" % ",".join(
                map(str, fixture["fc16"]["request_words"]))
            data += "static const Expected fields[] = {\n"
            for group in groups:
                for f in group["fields"]:
                    data += '{"%s",%d,%d},\n' % (f["name"], f["address"], 2 if f["type"] == "u32" else 1)
            (folder / "example.inc").write_text(data + "};\n")
            exe = folder / ("test.exe" if os.name == "nt" else "test")
            cxx = shlex.split(os.environ.get("CXX", "c++"))
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                           "-I", str(COMP / "application/cabinet"), "-c",
                           str(Path(__file__).with_name("cabinet_identity.c")),
                           "-o", str(folder / "identity.o")], check=True)
            subprocess.run(cxx + ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-pedantic", "-pthread",
                         "-fno-exceptions", "-fno-rtti", "-I", str(folder),
                         "-I", str(COMP / "gmr/include"), "-I", str(COMP / "application/cabinet"),
                         str(Path(__file__).with_name("cabinet_gmr.cpp")),
                         str(COMP / "gmr/src/gmr.cpp"), str(COMP / "gmr/src/gmr_cabinet.cpp"),
                         str(folder / "identity.o"), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
