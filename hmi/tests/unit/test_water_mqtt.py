"""Exercise the same fragment assembler, decoder and freshness logic as the live panel."""
from pathlib import Path
import os, shlex, subprocess, tempfile, unittest

class WaterMQTT(unittest.TestCase):
    def test_v1(self):
        components=Path(__file__).resolve().parents[2]/"firmware/components"
        comm=components/"communication"
        with tempfile.TemporaryDirectory() as tmp:
            exe=Path(tmp)/"water.exe"
            subprocess.run(shlex.split(os.environ.get("CXX","c++"))+[
                "-std=c++17","-Wall","-Wextra","-Werror","-DHMI_WATER_LIVE=1",
                "-I",str(comm/"include"),"-I",str(comm/"src"),"-I",str(components/"gmr/include"),
                str(Path(__file__).parent/"communication/water_v1.cpp"),
                str(comm/"src/communication_energy_update.cpp"),str(comm/"src/communication_mqtt_session.cpp"),
                str(components/"gmr/src/gmr_water.cpp"),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
