"""Convert one Cabinet v1 JSON on the PC and update only the inactive data slot.

No hardware access without --upload. Requires esptool 4.x only for USB.
"""
import argparse
import binascii
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import cabinet_export as catalog

OFFSET=0x460000
SLOT=0x40000
PREFIX=struct.Struct("<4sIIHH")
HEADER=PREFIX.size+4
FIXED=struct.Struct("<HBBBB")
FIELDS=("id","address","name","room","location","terms","relay","phase","fid",
        "breaker","meter","rating","warning","note","source","details")
FLAGS=("input","spare","address_only","motor","light","issue","no_protection","no_fid","no_breaker")
ICONS=("PHASE","RCD","BREAKER","METER","RELAY","INPUT","OUTPUT",
       "WINDOW","BLIND","LIGHT","PUMP","SOCKET","VALVE","GENERIC","SPARE","UNKNOWN")


def pack(data,generation):
    catalog.check(1<=generation<=0xffffffff,"Invalid inventory generation")
    rows=catalog.validate(data)
    rooms=sorted({v.get("room","") for v in rows},key=lambda s:(not s,catalog.fold(s),s))
    extended=any("power_supply" in v for v in rows)
    columns=FIELDS+("supply","voltage") if extended else FIELDS
    out=bytearray()
    def text(s):
        out.extend((s or "").encode("utf-8")+b"\0")
    text(data["export_date"])
    for room in rooms:
        text(room)
    for v in rows:
        fields,flags,links=catalog.record(v,rows,{})
        bits=sum(1<<i for i,k in enumerate(FLAGS) if flags[k])
        out.extend(FIXED.pack(bits,ICONS.index(catalog.icon(v)),
                              *(int(v[k])+1 if k in v else 0 for k in ("metered","ups")),len(links)))
        for key in columns:
            text(fields.get(key))
        for link in links:
            text(link)
    catalog.check(HEADER+len(out)<=SLOT,"Inventory exceeds the 256 KiB panel slot")
    head=PREFIX.pack(b"CBI2" if extended else b"CBI1",generation,len(out),len(rows),len(rooms))
    return head+struct.pack("<I",binascii.crc32(head+out))+out


def inspect(blob, *, bindings=None):
    if len(blob)<HEADER:
        return None
    magic,gen,n,count,rooms=PREFIX.unpack_from(blob)
    end=HEADER+n
    if magic not in (b"CBI1",b"CBI2") or not gen or not 1<=rooms<=count<=1024 or end>min(SLOT,len(blob)):
        return None
    if binascii.crc32(blob[:PREFIX.size]+blob[HEADER:end])!=struct.unpack_from("<I",blob,PREFIX.size)[0]:
        return None
    columns=FIELDS+("supply","voltage") if magic==b"CBI2" else FIELDS
    pos=HEADER
    def text():
        nonlocal pos
        start=pos
        pos=blob.index(b"\0",pos,end)+1
        return blob[start:pos-1].decode("utf-8")
    try:
        revision=text()
        if len(revision)!=10:
            return None
        for _ in range(rooms):
            text()
        warnings={}
        pairs=[]
        for _ in range(count):
            bits,icon,metered,ups,links=FIXED.unpack_from(blob,pos)
            pos+=FIXED.size
            if bits>>len(FLAGS) or icon>=len(ICONS) or max(metered,ups)>2 or links>64:
                return None
            row={k:text() for k in columns}
            if row.get("supply") and not row.get("voltage"):
                return None
            if not all(row[k] for k in ("id","name","terms","source")):
                return None
            if (bits&1 and not row["address"]) or (row["relay"] and "/O" not in row["address"]):
                return None
            if bindings is not None:
                pairs.append((row["id"],row["address"]))
            if row["warning"]:
                warnings[row["id"]]=row["warning"]
            for _ in range(links):
                if not text():
                    return None
        if pos!=end:
            return None
        if bindings is not None:
            bindings.extend(pairs)
        return gen,revision,warnings
    except (ValueError,struct.error):
        return None


def active_slot(slots):
    valid=[(meta[0],-i) for i,b in enumerate(slots) if (meta:=inspect(b))]
    return -max(valid)[1] if valid else None


def review_index(blob):
    # Reject ambiguous comparisons after selecting the same slot as firmware.
    # Never silently fall back to an older generation.
    pairs=[]
    meta=inspect(blob,bindings=pairs)
    catalog.check(meta,"Invalid comparison inventory")
    ids={}
    addresses={}
    for key,address in pairs:
        catalog.check(key not in ids,"Duplicate inventory ID "+key)
        ids[key]=address
        if address:
            catalog.check(address not in addresses,"Duplicate inventory address "+address)
            addresses[address]=key
    return meta[1],meta[2],ids,addresses


def review_changes(old,new):
    date,warnings,ids,addresses=review_index(old)
    next_date,next_warnings,next_ids,next_addresses=review_index(new)
    changes=[]
    if next_date<date:
        changes.append(f"Older export date: {date} -> {next_date}")
    for key in sorted(warnings.keys()-next_warnings.keys()):
        changes.append(f"Removed warning: {key}")
    for key in sorted(ids.keys()-next_ids.keys()):
        changes.append(f"Removed ID: {key}")
    for key in sorted(ids.keys() & next_ids.keys()):
        if ids[key]!=next_ids[key]:
            changes.append(f"Moved {key}: {ids[key] or '(none)'} -> {next_ids[key] or '(none)'}")
    for address in sorted(addresses.keys() & next_addresses.keys()):
        if addresses[address]!=next_addresses[address]:
            changes.append(f"Reassigned {address}: {addresses[address]} -> {next_addresses[address]}")
    return changes


def plan(data,slots,previous=None):
    idx=active_slot(slots)
    if idx is None:
        catalog.check(all(all(x==255 for x in b) for b in slots),
                      "Unrecognized contents in both slots. No write attempted.")
    old=slots[idx] if idx is not None else previous
    gen=inspect(old)[0]+1 if idx is not None else 1
    packed=pack(data,gen)
    catalog.check(inspect(packed),"Invalid generated inventory")
    if idx is not None and old[:4]==packed[:4] and old[HEADER:len(packed)]==packed[HEADER:] and old[8:16]==packed[8:16]:
        return None,packed,[]
    return (0 if idx is None else 1-idx),packed,review_changes(old,packed) if old is not None else []


def partition_ok(table):
    # Require the dedicated subtype, exact bounds and no overlapping partition.
    if len(table)!=3072:
        return False
    hits=0
    for pos in range(0,len(table)-31,32):
        magic,kind,sub,offset,size,label,flags=struct.unpack_from("<HBBII16sI",table,pos)
        if magic in (0xffff,0xebeb):
            break
        if magic!=0x50aa:
            return False
        if label.rstrip(b"\0")==b"cabinet":
            if (kind,sub,offset,size,flags)!=(1,0x40,OFFSET,2*SLOT,0):
                return False
            hits+=1
        elif offset<OFFSET+2*SLOT and offset+size>OFFSET:
            return False
    return hits==1


def update(data,device,previous,confirm):
    with tempfile.TemporaryDirectory() as td:
        table,raw,patch=[Path(td)/name for name in ("table","current","next")]
        try:
            device("read_flash","0x8000","0xc00",table,start=True)
            catalog.check(partition_ok(table.read_bytes()),
                          "Cabinet partition missing or incompatible. Install the USB-capable firmware and table once.")
            device("read_flash",hex(OFFSET),hex(SLOT*2),raw)
            content=raw.read_bytes()
            catalog.check(len(content)==2*SLOT,"Incomplete slot read")
            slots=[content[:SLOT],content[SLOT:]]
            target,packed,changes=plan(data,slots,previous)
            if target is None:
                print("Inventory is already current.")
                return
            if changes:
                confirm(changes)
            patch.write_bytes(packed)
            address=hex(OFFSET+target*SLOT)
            device("write_flash",address,patch)
            device("verify_flash",address,patch)
            print("Verified Cabinet slot",target+1,"for",data["export_date"])
        finally:
            device("flash_id",reset=True)


def usb(port):
    import esptool
    from serial.tools import list_ports
    catalog.check(esptool.__version__.startswith("4."),"Use esptool 4.x in the ESP-IDF environment.")
    def detect():
        return [(p.device,p.serial_number) for p in list_ports.comports()
                if (p.vid,p.pid)==(0x303a,0x1001) and (not port or port==p.device)]
    ports=detect()
    catalog.check(len(ports)==1 and ports[0][1],"Connect one ESP32-S3 native USB port or specify --port.")
    path,serial=ports[0]
    def command(op,*args,start=False,reset=False):
        catalog.check(detect()==[(path,serial)],"USB identity changed. Stopping.")
        cmd=[sys.executable,"-m","esptool","--chip","esp32s3","--port",path,
             "--before","default_reset" if start else "no_reset","--after","hard_reset" if reset else "no_reset",
             "--connect-attempts","3","--baud","460800",op,*map(str,args)]
        result=subprocess.run(cmd,capture_output=True,timeout=140)
        catalog.check(not result.returncode,op+" failed. Check USB and the panel boot mode.")
        if op=="verify_flash":
            catalog.check(b"verify OK" in result.stdout,"Readback failed")
    return command


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("json",type=Path,nargs="?",help="Cabinet JSON, or omit to open a file chooser")
    parser.add_argument("--previous",type=Path,help="optional comparison for the first import")
    parser.add_argument("--port",help="native panel USB port")
    parser.add_argument("--upload",action="store_true",help="update data via USB and restart the panel")
    args=parser.parse_args()
    def confirm(changes):
        for change in changes:
            print(change)
        answer=input("Review inventory changes. Type UPDATE to continue: ")
        catalog.check(answer=="UPDATE","Cancelled before writing.")
    try:
        if not args.json:
            from tkinter import Tk,filedialog
            root=Tk()
            root.withdraw()
            result=filedialog.askopenfilename(title="Cabinet v1",filetypes=[("JSON","*.json")])
            root.destroy()
            if not result:
                return
            args.json=Path(result)
        data=catalog.read_json(args.json)
        blob=pack(data,1)
        previous=pack(catalog.read_json(args.previous),1) if args.previous else None
        print(f"Cabinet {data['export_date']}: {len(data['circuits'])} circuits, {len(data['inputs'])} inputs, "
              f"{len(inspect(blob)[2])} warning(s), {len(blob)} bytes.")
        if previous and not args.upload:
            for change in review_changes(previous,blob):
                print(change)
        if args.upload:
            update(data,usb(args.port),previous,confirm)
    except (ValueError,OSError,EOFError,subprocess.TimeoutExpired,ImportError) as exc:
        parser.error(str(exc))


if __name__=="__main__":
    main()
