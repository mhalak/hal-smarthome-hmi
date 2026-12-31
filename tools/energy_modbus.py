"""Encode a fresh Energy v1 sample for offline RTU bank comparison.

No slave, address, polling, writes or equipment controls. The caller supplies
an observation age, sequence and independent source heartbeat.
"""
import argparse
from decimal import Decimal
import json
from pathlib import Path

import energy_update

MAPPING=Path(__file__).resolve().parents[1]/"shared/config/communication_signal_mapping.v1.json"
KEYS={
    "pv_power":"pv_w", "grid_power":"grid_w", "house_power":"house_w",
    "l1_current":"l1_a", "l2_current":"l2_a", "l3_current":"l3_a",
    "l1_power":"l1_w", "l2_power":"l2_w", "l3_power":"l3_w",
    "pv_today_energy":"pv_today_kwh", "house_today_energy":"house_today_kwh",
    "tariff_high_energy":"vt_kwh", "tariff_low_energy":"nt_kwh",
    "battery_power":"battery_w", "battery_soc":"battery_pct",
}


def _extended(words, consumers, invalid_mask):
    """Keep offsets 0..28 and add quality and eight consumers before commit."""
    commit = words.pop()
    items = consumers.get("items", [])
    count = {"invalid": 0xFF, "missing": 0xFE}.get(consumers["state"], len(items))
    words.extend([invalid_mask, 0xE200 | count, 0, 0])
    for k, item in enumerate(items):
        name = item["name"].encode("ascii").ljust(20, b"\0")
        words.extend(int.from_bytes(name[i:i+2], "big") for i in range(0, 20, 2))
        watts = {"missing": 0xFFFFF, "invalid": 0xFFFFE}.get(item["state"])
        if watts is None:
            watts = int(item["value"])
        words[31+k//4] |= (watts >> 16) << (12-4*(k%4))
        words.append(watts & 0xFFFF)
    words.extend([0] * (11*(8-len(items))))
    words.append(commit)


def encode(payload, *, sequence, heartbeat, age_ms, timeout_ms, version=1):
    """Return relative registers and explicit omissions, never a bus frame."""
    if type(version) is not int or version not in (1, 2):
        raise ValueError("unsupported Energy RTU version")
    if type(sequence) is not int or not 1<=sequence<=65535:
        raise ValueError("sequence must be 1..65535")
    if type(heartbeat) is not int or not 0<=heartbeat<=65535:
        raise ValueError("heartbeat must be 0..65535")
    if type(age_ms) is not int or type(timeout_ms) is not int:
        raise ValueError("age and timeout must be integer milliseconds")
    sample=energy_update.evaluate(payload,age_ms,timeout_ms)
    if sample["message"]!="accepted" or age_ms>timeout_ms:
        raise ValueError("no fresh Energy v1 sample")
    mapping=json.loads(MAPPING.read_text(encoding="utf-8"))
    words=[0]*(mapping["modbus_rtu"]["commit_offset"]+1)
    words[0]=words[-1]=sequence
    words[1]=heartbeat
    invalid=[]
    invalid_mask=0
    for signal in mapping["signals"]:
        key=KEYS[signal["id"]]
        field=sample["fields"][key]
        if field["state"]!="valid":
            if field["state"]=="invalid":
                invalid.append(key)
                invalid_mask |= 1 << signal["validity_bit"]
            continue
        width={"s32":4,"u32":4,"u16":2}[signal["type"]]
        scaled=Decimal(str(field["value"])).scaleb(signal["decimals"])
        if signal["word_order"]!="high_first" or scaled!=int(scaled):
            raise ValueError("unsupported Energy layout or precision")
        raw=int(scaled).to_bytes(width,"big",signed=signal["type"]=="s32")
        offset=signal["reg_offset"]
        for pos in range(0,width,2):
            words[offset+pos//2]=int.from_bytes(raw[pos:pos+2],"big")
        words[2]|=1<<signal["validity_bit"]
    if version == 2:
        _extended(words, sample["consumers"], invalid_mask)
    unmapped=["consumers"] if version == 1 and sample["consumers"]["state"]!="missing" else []
    return {"words":words,"invalid":invalid,"unmapped":unmapped}


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sample",type=Path,help="raw Energy v1 JSON file")
    parser.add_argument("--version", type=int, choices=(1, 2), default=1, help="RTU bank version")
    for option in ("sequence","heartbeat","age-ms","timeout-ms"):
        parser.add_argument("--"+option,type=int,required=True)
    args=vars(parser.parse_args())
    try:
        with args.pop("sample").open("rb") as source:
            result=encode(source.read(energy_update.MAX_PAYLOAD+1),**args)
    except (OSError,ValueError) as exc:
        parser.error(str(exc))
    print(json.dumps(result))


if __name__=="__main__":
    main()
