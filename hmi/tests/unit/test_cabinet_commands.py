"""Compile the commissioned popup transport with the shared gateway wire vectors."""
import json
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest


class CabinetCommands(unittest.TestCase):
    def test_gateway_contract(self):
        unit = Path(__file__).resolve().parent
        root = unit.parents[2]
        comp = root / "hmi/firmware/components"
        vectors = json.loads((root / "shared/fixtures/cabinet/commands_v1.json").read_text())
        self.assertEqual(vectors["contract"], "smarthome.cabinet.commands/1")
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            data = ""
            for key in ("offer", "command", "accepted", "rejected"):
                values = ",".join(map(str, bytes.fromhex(vectors[key])))
                data += f"static const uint8_t {key}[] = {{{values}}};\n"
            (folder / "vectors.inc").write_text(data)
            exe = folder / "test.exe"
            args = shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(folder),
                "-I", str(comp / "communication/include"), "-I", str(comp / "communication/esp"),
                "-I", str(comp / "gmr/include"), "-I", str(unit / "communication"),
                str(unit / "communication/cabinet_commands.c"), "-o", str(exe)]
            for flags in ([], ['-DHMI_CABINET_ROUTES_FILE="test_routes.inc"']):
                subprocess.run(args + flags, check=True)
                subprocess.run([exe], check=True)
