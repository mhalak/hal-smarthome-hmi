"""Round-trip synthetic Cabinet inventories through the host and panel readers."""
import binascii
import json
import os
from pathlib import Path
import shlex
import struct
import subprocess
import sys
import tempfile
import unittest

HMI = Path(__file__).resolve().parents[2]
ROOT = HMI.parent
APP = HMI/"firmware/components/application"
sys.path.insert(0,str(HMI/"scripts"))
import cabinet_export as export
import cabinet_update as update


def sample():
    return json.loads((ROOT/"shared/fixtures/cabinet/v1/example.json").read_text(encoding="utf-8"))


class CabinetJson(unittest.TestCase):
    def test_single_file(self):
        data=sample()
        with tempfile.TemporaryDirectory() as td:
            src=Path(td)/"test.json"
            dest=Path(td)/"inventory.inc"
            src.write_text(json.dumps(data),encoding="utf-8-sig")
            export.write(src,dest)
            before=dest.read_bytes()
            self.assertIn(b"CI_BLIND",before)
            for raw in ('{"schema":0,"schema":"cabinet"}','{"inputs":[{"x":1,"x":2}]}',
                        '{"x":NaN}', '{"x":Infinity}', '{}', '[]'):
                src.write_text(raw)
                with self.assertRaises(ValueError):
                    export.write(src,dest)
                self.assertEqual(before,dest.read_bytes())

    def test_gateway_entity_metadata(self):
        data=sample()
        data["inputs"][0]["entity"]="light.original"
        expected=update.pack(data,8)
        data["circuits"][1]["gateway_entity"]="East_Shade"
        data["circuits"][3]["gateway_entity"]="R54_S7O4"
        data["inputs"][0]["gateway_entity"]="S7I1"
        self.assertEqual(update.pack(data,8),expected)
        self.assertEqual(data["inputs"][0]["entity"],"light.original")
        for key,pos,bad in (("circuits",1,""),("circuits",1," East"),("inputs",0,None),
                            ("inputs",0,"R54_S7O4"),("inputs",0,"a"*257),
                            ("circuits",0,"Unsafe"),("circuits",5,"Spare"),
                            ("circuits",6,"Breaker")):
            row=data[key][pos]
            original=dict(row)
            row["gateway_entity"]=bad
            with self.subTest(key=key,pos=pos,bad=bad), self.assertRaises(ValueError):
                update.pack(data,8)
            row.clear()
            row.update(original)

    def test_missing_and_invalid_values(self):
        for key,bad in (("schema","other"),("export_date","2026-02-29"),
                        ("source_modified_utc","yesterday"),("version",True),
                        ("extra",1),("confirmed_only",False),("inputs",None)):
            with self.subTest(key=key),self.assertRaises(ValueError):
                export.generate({**sample(),key:bad})
        for patch in (dict(outpuut=3),dict(output=-1),dict(slave=0),dict(output=0),
                      dict(name="  "),dict(name="bad\nline"),dict(output_rows=[True]),
                      dict(metered="no"),dict(fid_applicable=False),dict(icon="unsupported"),
                      dict(meter_terminals={"7":"A"}),dict(address="S7/O8"),dict(input_row=1),
                      dict(phase="L4"),dict(meter_display=[]),dict(ups=None)):
            data=sample()
            data["circuits"][0].update(patch)
            with self.subTest(patch=patch),self.assertRaisesRegex(ValueError,r"circuits\[0\]"):
                export.generate(data)
        for links in (["R9999"],["R51","R51"],[None]):
            data=sample()
            data["inputs"][0]["relays"]=links
            with self.assertRaisesRegex(ValueError,r"inputs\[0\].relays"):
                export.generate(data)

    def test_english_icons_and_numeric_zero(self):
        for name,icon in [("Hall shutter - up","BLIND"),("Screen","BLIND"),
                          ("Roof window","WINDOW"),("Door - pulse","WINDOW"),
                          ("Pump","PUMP"),("Main valve","VALVE"),("Wall outlet","SOCKET")]:
            self.assertEqual(export.icon({"name":name}),icon)
        row=sample()
        row["circuits"][0].update(travel_s=0,power_w=0,icon="light")
        text=export.generate(row)
        for token in ("Travel 0 s","Rated power 0 W","CI_LIGHT"):
            self.assertIn(token,text)

    def test_slot_recovery_and_removals(self):
        data=sample()
        a=update.pack(data,1)
        data["circuits"][0].pop("warning")
        b=update.pack(data,2)
        self.assertEqual(update.review_changes(a,b),["Removed warning: R51"])
        self.assertEqual(update.active_slot([a,b]),1)
        self.assertEqual(update.active_slot([b,a]),0)
        self.assertIsNone(update.active_slot([b"",b""]))
        for broken in (b"",b[:24],b[:-1],b[:4]+b"\0"*4+b[8:],b[:-1]+b"x"):
            self.assertEqual(update.active_slot([a,broken]),0)
        self.assertEqual(update.active_slot([a+b"\xff"*128,b""]),0)
        with self.assertRaises(ValueError):
            update.pack(data,0)

    def test_binding_review(self):
        data=sample()
        old=update.pack(data,8)
        row=data["circuits"][0]
        row.update(power_supply={"voltage_v":12},name="Renamed")
        blank=bytes([255])*update.SLOT
        self.assertEqual(update.plan(data,[blank,blank],old)[2],[])
        row.update(output=9,address="S7/O9")
        data["export_date"]="2026-01-14"
        data["circuits"][2]["relay"]="R99"
        data["inputs"].pop()
        expected=["Older export date: 2026-01-15 -> 2026-01-14",
                  "Removed ID: R53","Removed ID: S7/I2",
                  "Moved R51: S7/O1 -> S7/O9","Reassigned S7/O3: R53 -> R99"]
        self.assertEqual(update.plan(data,[blank,blank],old)[2],expected)
        new=update.pack(data,9)
        self.assertEqual(update.plan(data,[blank,old],new)[2],expected)
        self.assertEqual(update.plan(data,[old,new])[2],[])
        self.assertEqual(update.plan(sample(),[old,new])[0],0)

    def test_ambiguous_active_slot_is_never_replaced(self):
        old=update.pack(sample(),3)
        latest=update.pack(sample(),4)
        for key,duplicate in [(b"R52",b"R51"),(b"S7/O2",b"S7/O1")]:
            altered=latest.replace(b"\0"+key+b"\0",b"\0"+duplicate+b"\0")
            head=altered[:update.PREFIX.size]
            body=altered[update.HEADER:]
            blob=head+struct.pack("<I",binascii.crc32(head+body))+body
            self.assertEqual(update.active_slot([old,blob]),1)
            with self.assertRaisesRegex(ValueError,"Duplicate inventory"):
                update.plan(sample(),[old,blob])

    def test_device_update(self):
        data=sample()
        blank=b"\xff"*(2*update.SLOT)
        flash=bytearray(blank)
        entry=struct.pack("<HBBII16sI",0x50aa,1,0x40,update.OFFSET,len(flash),b"cabinet",0)
        table=entry.ljust(3072,b"\xff")
        writes=[]
        resets=[]
        def usb(op,*args,**kw):
            if op=="read_flash":
                args[2].write_bytes(table if args[0]=="0x8000" else flash)
            elif op=="flash_id":
                self.assertTrue(kw.get("reset"))
                resets.append(1)
            else:
                pos=int(args[0],0)-update.OFFSET
                self.assertIn(pos,(0,update.SLOT))
                content=args[1].read_bytes()
                if op=="write_flash":
                    writes.append(pos)
                    flash[pos:pos+len(content)]=content
                else:
                    self.assertEqual(op,"verify_flash")
                    self.assertEqual(flash[pos:pos+len(content)],content)
        def deny(removed):
            self.assertEqual(removed,["Removed warning: R51"])
            raise ValueError("review")
        update.update(data,usb,None,deny)
        update.update(data,usb,None,deny)
        self.assertEqual(writes,[0])
        first=flash[:update.SLOT]
        data["circuits"][0].pop("warning")
        with self.assertRaisesRegex(ValueError,"review"):
            update.update(data,usb,None,deny)
        self.assertEqual(writes,[0])
        update.update(data,usb,None,lambda ids:None)
        self.assertEqual(flash[:update.SLOT],first)
        self.assertEqual(writes,[0,update.SLOT])
        data["circuits"][0].update(output=9,address="S7/O9")
        before=bytes(flash)
        def reject_move(items):
            self.assertEqual(items,["Moved R51: S7/O1 -> S7/O9"])
            raise ValueError("review")
        with self.assertRaisesRegex(ValueError,"review"):
            update.update(data,usb,update.pack(data,5),reject_move)
        self.assertEqual(before,flash)
        table=table.replace(b"cabinet",b"unknown")
        with self.assertRaisesRegex(ValueError,"partition"):
            update.update(data,usb,None,deny)
        self.assertEqual(len(resets),6)
        self.assertEqual(writes,[0,update.SLOT])
        with self.assertRaises(ValueError):
            update.plan(data,[b"unknown",b""])

    def test_schema_and_documentation(self):
        schema=json.loads(export.SCHEMA.read_text(encoding="utf-8"))
        export.Draft202012Validator.check_schema(schema)
        doc=(HMI/"docs/architecture/cabinet-json-v1.md").read_text(encoding="utf-8")
        for obj in [schema,*schema["$defs"].values()]:
            for key,prop in obj["properties"].items():
                self.assertIn("`"+key+"`",doc)
                self.assertTrue(prop.get("description"),key)

    def test_supply(self):
        data=sample()
        row=data["circuits"][0]
        for invalid in [None, {"voltage_v":0}, {"voltage_v":True}, {"id":""}, {"watts":12}]:
            row["power_supply"]=invalid
            with self.assertRaises(ValueError):
                update.pack(data,1)
        for obj in [{}, {"voltage_v":12}, {"id":"PS1"}]:
            row["power_supply"]=obj
            blob=update.pack(data,2)
            self.assertEqual(blob[:4],b"CBI2")
            self.assertIsNotNone(update.inspect(blob))
        data["inputs"][0]["power_supply"]={}
        with self.assertRaises(ValueError):
            update.pack(data,2)

    def test_native_loader(self):
        data=sample()
        original=update.pack(data,1)
        data["circuits"][0]["name"]="New blind"
        data["circuits"][0]["power_supply"]={"id":"PS1","voltage_v":12}
        newer=update.pack(data,2)
        self.assertEqual(original[:4],b"CBI1")
        self.assertEqual(newer[:4],b"CBI2")
        with tempfile.TemporaryDirectory() as td:
            exe=Path(td)/"reader.exe"
            subprocess.run(shlex.split(os.environ.get("CC","cc"))+[
                "-std=c11","-Wall","-Wextra","-Werror","-I",str(APP/"cabinet"),
                "-I",str(APP/"gui_framework"),str(APP/"cabinet/cabinet_store.c"),
                str(Path(__file__).with_name("cabinet_reader.c")),"-o",str(exe)],check=True)
            blob=Path(td)/"slots.bin"
            for left,right,expected in [(original,newer,"new"),(newer,original,"new"),
                                        (original,newer[:-4],"old"),(original,b"","old"),
                                        (b"",b"","none"),(b"CBI1",b"bad","none")]:
                blob.write_bytes(left.ljust(update.SLOT,b"\xff")+right.ljust(update.SLOT,b"\xff"))
                subprocess.run([exe,blob,expected],check=True)
