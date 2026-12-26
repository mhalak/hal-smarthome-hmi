"""Exercise boot from real CBI bytes through a read-only ESP partition double."""
import binascii
import json
import os
from pathlib import Path
import shlex
import struct
import subprocess as sp
import sys
import tempfile
import unittest

UNIT = Path(__file__).resolve().parent
HMI = UNIT.parents[1]
COMP = HMI / "firmware/components"
BSP = COMP / "bsp/storage"
APP = COMP / "application"
sys.path.insert(0, str(HMI / "scripts"))
import cabinet_update as codec


def corrupted(blob, pos, renew=False):
    data = bytearray(blob)
    data[pos] ^= 1
    if renew:
        struct.pack_into("<I", data, 16, binascii.crc32(data[:16] + data[20:]))
    return bytes(data)


class CabinetStorage(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        cls.work = Path(temp.name)
        cls.exe = cls.work / ("boot.exe" if os.name == "nt" else "boot")
        flags = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", "-UNDEBUG",
                 "-fsanitize=undefined", "-fno-sanitize-recover=undefined"]
        for inc in (UNIT / "cabinet_storage", BSP, APP / "cabinet", APP / "gui_framework"):
            flags += ["-I", str(inc)]
        sp.run(shlex.split(os.environ.get("CC", "cc")) + flags + [
            str(BSP / "storage_cabinet.c"), str(APP / "cabinet/cabinet_store.c"),
            str(UNIT / "cabinet_storage/cabinet_boot.c"), "-o", str(cls.exe)], check=True)
        data = json.loads((HMI.parent / "shared/fixtures/cabinet/v1/example.json").read_text(encoding="utf-8"))
        cls.old = codec.pack(data, 1)
        data["circuits"][0].update(name="Middle", power_supply={"id": "PS1", "voltage_v": 12})
        cls.mid = codec.pack(data, 2)
        data["circuits"][0]["name"] = "Latest"
        cls.new = codec.pack(data, 3)
        cls.tie = codec.pack(data, 2)

    def boot(self, left, right, expected, fault="ok"):
        path = self.work / "slots.bin"
        path.write_bytes(left.ljust(codec.SLOT,b"\xff") + right.ljust(codec.SLOT,b"\xff"))
        run = sp.run([str(self.exe), str(path), fault, expected], capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, f"{expected} {fault} rc={run.returncode} {run.stderr}")

    def test_select_latest_valid(self):
        old, mid, new = self.old, self.mid, self.new
        self.assertEqual((old[:4],mid[:4]), (b"CBI1",b"CBI2"))
        for name, a, b, slot, expected in [
            ("old-first",old,b"",0,"Study shutter"), ("old-second",b"",old,1,"Study shutter"),
            ("v2-first",mid,b"",0,"Middle"), ("v2-second",b"",mid,1,"Middle"),
            ("both-v2",mid,new,1,"Latest"), ("newest-first",new,mid,0,"Latest"),
            ("tie",mid,self.tie,0,"Middle"), ("mixed",old,mid,1,"Middle"),
            ("crc-v2",mid,corrupted(new,16),0,"Middle"),
            ("crc-v1",corrupted(new,21),old,1,"Study shutter"),
            ("truncated",mid,new[:-5],0,"Middle"),
            ("bad-last-field",corrupted(new,-1,True),mid,1,"Middle"),
            ("bad-revision",old,corrupted(new,30,True),0,"Study shutter"),
            ("lost-both",corrupted(new,16),old[:-5],None,"invalid"),
            ("empty",b"",b"",None,"unmapped"), ("future",b"CBI3",b"CBI0",None,"unmapped")
        ]:
            with self.subTest(case=name):
                self.assertEqual(codec.active_slot([a,b]),slot)
                self.boot(a,b,expected)

    def test_partition_io(self):
        for fault in ("missing","short","moved","read","retry","left"):
            with self.subTest(fault=fault):
                expect = "Middle" if fault in ("retry","left") else "unmapped"
                self.boot(self.old,self.mid,expect,fault)

    def test_startup_order(self):
        text = (COMP / "platform_services/system_manager/system_manager.c").read_text(encoding="utf-8")
        boot = text[text.index("void system_manager_start(void)"):text.index("graphics_start(create_ui,")]
        self.assertIn("hmi_storage_cabinet_map(", boot)
        block = boot[boot.rindex("#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR"):].split("#endif", 1)[0]
        self.assertLess(block.index("hmi_storage_cabinet_map("),block.index("product_ui_load_cabinet("))
        self.assertEqual(text.count("product_ui_load_cabinet("),1)
