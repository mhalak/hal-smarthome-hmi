"""Real transport-to-durable-owner integration using a synthetic authority."""
from pathlib import Path
import json
import os
import shlex
import subprocess
import tempfile
import unittest
from test_communication_adapter import fixture_data, load_fixtures, FIXTURES, COMPONENT, GMR, TESTS

CFG = GMR.parent / "platform_services/configuration"
BSP = GMR.parent / "bsp/storage"
SYSTEM = GMR.parent / "platform_services/system_manager"
CLIMATE = GMR.parent / "application/climate_shared"
GUI = GMR.parent / "application/gui_framework"


class ManifestOwnerHandoffTests(unittest.TestCase):
    def test_both_transports_durable_owner(self):
        with tempfile.TemporaryDirectory() as directory:
            p = Path(directory)
            mapping = json.loads((FIXTURES / "test_mapping.json").read_text(encoding="utf-8"))
            generated = p / "fixture_data.cpp"
            generated.write_text(fixture_data(mapping, load_fixtures()), encoding="utf-8")
            inc = [arg for folder in (GMR / "include", COMPONENT / "include", COMPONENT / "src", CFG, BSP, SYSTEM, CLIMATE, GUI, TESTS)
                   for arg in ("-I", str(folder))]
            cc = shlex.split(os.environ.get("CC", "cc"))
            cxx = shlex.split(os.environ.get("CXX", "c++"))
            flags = ["-Wall", "-Wextra", "-Werror", "-pedantic", "-fsanitize=undefined", "-fno-sanitize-recover=undefined"]
            objects = []
            for source in (BSP / "storage_port.c", CFG / "hmi_record_store.c", CFG / "hmi_climate_schema.c", SYSTEM / "test_manifest_owner.c",
                           CLIMATE / "climate_gmr.c", GUI / "gmr_explorer_model.c"):
                obj = p / (source.stem + ".o")
                subprocess.run(cc + ["-std=c99"] + flags + inc + ["-c", str(source), "-o", str(obj)], check=True)
                objects.append(str(obj))
            sources = [TESTS / "manifest_owner_e2e.cpp", generated, CFG / "hmi_manifest_wire.cpp",
                       CFG / "hmi_gmr_config.cpp", GMR / "src/gmr.cpp", GMR / "src/gmr_ledger.cpp",
                       GMR / "collections/dynamic_collections.cpp", GMR / "collections/gmr_record.cpp"]
            sources.append(GMR / "src/gmr_cabinet.cpp")
            sources += sorted((COMPONENT / "src").glob("*.cpp"))
            exe = p / ("handoff.exe" if os.name == "nt" else "handoff")
            subprocess.run(cxx + ["-std=c++17", "-pthread", "-fno-exceptions", "-fno-rtti"] + flags + inc +
                           [str(s) for s in sources] + objects + ["-lm", "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
