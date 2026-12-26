"""Convert a private Cabinet v1 JSON export to an immutable local C index.

The optional companion header is parsed as text, never compiled or executed.
"""
import argparse
from datetime import date, datetime
from functools import lru_cache
import json
import os
from pathlib import Path
import re
import tempfile
import unicodedata
from jsonschema import Draft202012Validator, validators


def check(ok, message):
    if not ok:
        raise ValueError(message)


def fold(s):
    s = unicodedata.normalize("NFD", s.lower().replace("đ", "d"))
    return "".join(c for c in s if c not in "_./-" and not unicodedata.combining(c))


def string(s):
    # No raw controls, trigraphs or C string escapes from an imported label.
    return json.dumps(s, ensure_ascii=False).replace("?", r"\?")


def identifier(v):
    return v.get("relay") or v.get("breaker") or v.get("address")


SCHEMA = Path(__file__).resolve().parents[2]/"shared/schemas/cabinet.v1.schema.json"
MAX_JSON = 2*1024*1024


def _unique(pairs):
    result={}
    for key,value in pairs:
        check(key not in result, "Duplicate JSON property: "+key[:64])
        result[key]=value
    return result


def _invalid(token):
    raise ValueError("Invalid JSON number: "+token)


def read_json(path):
    with Path(path).open("rb") as src:
        raw=src.read(MAX_JSON+1)
    check(len(raw)<=MAX_JSON,"Cabinet file exceeds 2 MiB")
    try:
        return json.loads(raw.decode("utf-8-sig"),object_pairs_hook=_unique,parse_constant=_invalid)
    except RecursionError as exc:
        raise ValueError("Excessive JSON nesting") from exc


@lru_cache(maxsize=1)
def _schema():
    schema=json.loads(SCHEMA.read_text(encoding="utf-8"))
    # JSON Schema permits 1.0 as an integer. Addresses and row numbers use
    # decimal integer tokens, including in the generated C and binary index.
    strict=Draft202012Validator.TYPE_CHECKER.redefine("integer",lambda _,n:type(n) is int)
    return validators.extend(Draft202012Validator,type_checker=strict)(schema)


def check_text(obj,path):
    if isinstance(obj,dict):
        for k,v in obj.items():
            check_text(v,path+"."+k)
    elif isinstance(obj,list):
        for i,v in enumerate(obj):
            check_text(v,f"{path}[{i}]")
    elif isinstance(obj,str):
        check(obj.strip() and obj.isprintable() and len(obj.encode())<=512,
              path+": use nonblank printable text of at most 512 UTF-8 bytes")


def validate(data):
    error=next(_schema().iter_errors(data),None)
    if error:
        # Keep full private records out of diagnostics.
        msg=error.validator
        if msg in ("required","additionalProperties"):
            msg=error.message[:150]
        elif msg=="enum":
            msg="expected one of "+", ".join(error.validator_value)
        elif msg in ("type","const","minimum","maximum","maxLength","pattern"):
            msg+=" "+str(error.validator_value)
        elif msg=="anyOf":
            msg="expected an output address or a breaker"
        elif msg=="not":
            msg="incompatible fields"
        raise ValueError(f"{error.json_path}: {msg}")
    check_text(data,"$")
    for field,parse in (("export_date",date.fromisoformat),("source_modified_utc",datetime.fromisoformat)):
        if field in data:
            try:
                parse(data[field].removesuffix("Z"))
            except ValueError as exc:
                raise ValueError(field+": invalid calendar value") from exc
    outputs,inputs=data["circuits"],data["inputs"]
    check(len(outputs)+len(inputs)<=1024,"At most 1024 total records")
    ids,addresses,relays=set(),set(),set()
    gateway_names=set()
    protection={}
    supplies={}
    for group,rows,port,letter in (("circuits",outputs,"output","O"),("inputs",inputs,"input","I")):
        for i,v in enumerate(rows):
            where=f"{group}[{i}]."
            key=identifier(v)
            check(key not in ids,where+"duplicate identifier "+key)
            ids.add(key)
            if "gateway_entity" in v:
                name=v["gateway_entity"]
                check(name==name.strip() and name not in gateway_names,
                      where+"gateway_entity must be unique and have no surrounding whitespace")
                check("address" in v and ("input" in v or "relay" in v)
                      and not v.get("spare") and not v.get("warning"),
                      where+"gateway_entity requires an addressed input or relay without warnings")
                gateway_names.add(name)
            if "relay" in v:
                relays.add(key)
            if "address" in v:
                expected=f"S{v['slave']}/{letter}{v[port]}"
                check(v["address"]==expected,where+"address must be "+expected)
                check(expected not in addresses,where+"duplicate address "+expected)
                addresses.add(expected)
            if "power_supply" in v:
                supply=v["power_supply"]
                check("relay" in v or "breaker" in v,where+"power_supply needs a relay or breaker")
                if "id" in supply:
                    known=supplies.setdefault(supply["id"],{})
                    for k,source in (("voltage_v",supply),("breaker",v),("fid",v),("phase",v)):
                        if k in source:
                            check(known.setdefault(k,source[k])==source[k],
                                  where+k+" conflicts on "+supply["id"])
            if "breaker" in v:
                known=protection.setdefault(v["breaker"],{})
                for k in ("fid","phase","rated_a","fid_applicable"):
                    if k in v:
                        check(known.setdefault(k,v[k])==v[k],where+k+" conflicts on "+v["breaker"])
                check(not ("fid" in known and known.get("fid_applicable") is False),
                      where+"fid_applicable conflicts on "+v["breaker"])
    for i,v in enumerate(inputs):
        for relay in v.get("relays",[]):
            check(relay in relays,f"inputs[{i}].relays: unknown relay {relay}")
    return sorted(outputs+inputs, key=lambda x: 3 if x.get("scope") else 2 if x.get("spare")
                  else 1 if "input" in x else 0)


def verify_header(data, text):
    """Match the documented segments, including meter boundaries, independently."""
    check('"'+data["export_date"]+'", CAB_CONFIRMED' in text,"Wrong companion revision")
    assets={}
    for m in re.finditer(r'^\s*\{(.*), (CAB_(?:RELAY|METER|LOAD|BREAKER|RCD))\},\s*$',text,re.M):
        key,label,alias,loc=json.loads("["+re.sub(r"\bNULL\b","null",m[1])+"]")
        check(key not in assets,"Duplicate index key")
        assets[key]=(m[2],alias,loc)
    paths={}
    for n,body in re.findall(r'cabinet_confirmed_path_(\d+)\[\] = \{([^;]*)\};',text):
        path=re.findall(r'\{"([^"]+)", (CAB_\w+), CAB_CONFIRMED\}',body)
        check(n not in paths and path and len(path) == body.count("{") and
              all(assets.get(key,("",))[0]==kind for key,kind in path),"Unknown path node")
        paths[n]=[key for key,kind in path]
    branches={}
    for key,n,length in re.findall(r'\{"([^"]+)", cabinet_confirmed_path_(\d+), (\d+), NULL, 0, CAB_CONFIRMED\}',text):
        check(key not in branches and n in paths and len(paths[n])==int(length),"Invalid branch")
        branches[key]=paths[n]
    check(len(paths)==len(branches)==sum("breaker" in v for v in data["circuits"]),"Missing branches")
    for v in data["circuits"]:
        key=identifier(v)
        if "relay" in v:
            check(key in assets and assets[key][0]=="CAB_RELAY" and
                  v["address"] in re.findall(r"S\d+/O\d+", assets[key][2] or ""),
                  "Relay address differs")
        if "breaker" in v:
            expected=[v[k] for k in ("fid","breaker") if k in v]
            if v.get("metered"):
                expected.append("meter_"+v["breaker"])
            if "relay" in v:
                expected.append(v["relay"])
            elif not v.get("spare"):
                expected.append("load_"+v["breaker"])
            check(branches.get(key)==expected,"Documented path differs")
    return {k:x[1] for k,x in assets.items() if isinstance(x[1],str)}


def icon(v):
    name=fold(v.get("name",""))
    if v.get("spare"): return "SPARE"
    if v.get("scope"): return "RELAY"
    if "icon" in v:return v["icon"].upper()
    if v.get("type")=="S" and v.get("metered"): return "SOCKET"
    for token,pic in [("valve","VALVE"),("blind","BLIND"),("shutter","BLIND"),
                      ("screen","BLIND"),("window","WINDOW"),("door","WINDOW"),
                      ("pump","PUMP"),("socket","SOCKET"),("outlet","SOCKET")]:
        if token in name:return pic
    for token,pic in [("ventil","VALVE"),("rolet","BLIND"),("platno","BLIND"),
                      ("prozor","WINDOW"),("vrata","WINDOW"),("pumpa","PUMP")]:
        if token in name: return pic
    return "LIGHT" if v.get("type")=="L" else "GENERIC"


def record(v, rows, aliases):
    key=identifier(v)
    links=v.get("relays",[])
    location=" / ".join(dict.fromkeys(v[k] for k in ("floor","room") if k in v))
    details=[]
    for field,label,unit in [("direction","Direction",""),("travel_s","Travel"," s"),
                              ("power_w","Rated power"," W"),("wall","Wall",""),
                              ("code","Code",""),("label","Label",""),("mode","Mode",""),
                              ("legacy_breaker","Former breaker",""),("previous_address","Former input",""),
                              ("interlock","Interlock",""),("entity","Entity","")]:
        if field in v:
            details.append(f"{label} {v[field]}{unit}")
    if v.get("meter_display"):
        details.append("Display "+" / ".join(v["meter_display"]))
    for k,t in v.get("meter_terminals",{}).items():
        details.append(f"Terminal {k} {t}")
    if "meter_terminal_7_present" in v:
        details.append("Terminal 7 "+("present" if v["meter_terminal_7_present"] else "absent"))
    inputs=[r["address"] for r in rows if key in r.get("relays",[])]
    if inputs: details.append("Inputs "+", ".join(inputs))
    source=("Input row "+str(v["input_row"]) if "input" in v else
            "Output rows "+", ".join(map(str,v["output_rows"])))
    if "issue" in v: source+=f" / #{v['issue']}"
    if "type" in v: source+=" / "+v["type"]
    fields={k:v.get(k) for k in ("address","relay","phase","fid","breaker","room","warning","note")}
    fields.update(id=key, name=v.get("name","Address only" if v.get("scope") else "Spare"),
                  source=source, location=location or None, details="  /  ".join(details) or None)
    if "rated_a" in v: fields["rating"]=str(v["rated_a"])+" A"
    if v.get("metered"): fields["meter"]=v.get("meter_id") or v.get("meter_display",["Meter"])[0]
    if "power_supply" in v:
        ps=v["power_supply"]
        fields["supply"]=ps.get("id")
        fields["voltage"]=str(ps["voltage_v"])+" V" if "voltage_v" in ps else "?"
    terms=[*fields.values(),v.get("search"),*links]
    if v.get("fid"): terms.append("fid "+v["fid"][1:])
    terms.extend(aliases.get(k) for k in (key,v.get("breaker"),v.get("fid")))
    fields["terms"]=" ".join(dict.fromkeys(fold(x) for x in terms if x))
    check(len(fields["terms"].encode())<2048 and len(location.encode())<=130,
          key+": search text exceeds 2047 bytes or location exceeds 130 bytes")
    no_fid=v.get("fid_applicable") is False
    no_breaker=v.get("breaker_applicable") is False
    flags=dict(input="input" in v, spare=v.get("spare"),address_only=v.get("scope"),
                             motor=v.get("type")=="M", light=v.get("type")=="L", issue="issue" in v,
                             no_protection=no_fid and no_breaker,
                             no_fid=no_fid and not no_breaker,
                             no_breaker=no_breaker and not no_fid)
    return fields,flags,links


def line(v,rows,aliases):
    fields,flags,links=record(v,rows,aliases)
    out=["."+k+"="+string(val) for k,val in fields.items() if val]
    for k in ("metered","ups"):
        if k in v: out.append("."+k+"="+("CAB_YES" if v[k] else "CAB_NO"))
    for name,present in flags.items():
        if present: out.append("."+name+"=true")
    if links:
        out.append(".links=(const char *const[]){"+",".join(map(string,links))+"}")
        out.append(".link_count="+str(len(links)))
    out.append(".icon=CI_"+icon(v))
    return "    {"+", ".join(out)+"},"


def generate(data, header=None):
    rows=validate(data)
    aliases=verify_header(data, header) if header is not None else {}
    rooms=sorted({v.get("room","") for v in rows}, key=lambda s:(not s,fold(s)))
    return "\n".join(["/* PRIVATE: generated from Cabinet v1. Do not publish. */",
        'static const char *const site_rooms[] = {'+",".join(map(string,rooms))+"};",
        'static const cab_record_t site_rows[] = {',*(line(x,rows,aliases) for x in rows),"};",
        'static const cab_catalog_t site_catalog = {'+string(data["export_date"])+
        ', site_rows, '+str(len(rows))+', site_rooms, '+str(len(rooms))+'};',""])


def write(source, output, companion=None):
    root=Path(__file__).resolve().parents[2]
    check(not output.resolve().is_relative_to(root) and output.suffix==".inc",
          "Use a private .inc file outside the repository")
    data=read_json(source)
    result=generate(data,companion.read_text(encoding="utf-8-sig") if companion else None)
    atomic_write(output,result.encode("utf-8"))


def atomic_write(output,content):
    with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as f:
        temp=Path(f.name)
        try:
            f.write(content)
            f.close()
            os.replace(temp,output)
        finally:
            f.close()
            temp.unlink(missing_ok=True)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("json",type=Path)
    parser.add_argument("output",type=Path,nargs="?",help="optional private .inc for a build")
    parser.add_argument("--header",type=Path)
    args=parser.parse_args()
    try:
        if args.output:
            write(args.json,args.output,args.header)
        else:
            data=read_json(args.json)
            generate(data,args.header.read_text(encoding="utf-8-sig") if args.header else None)
            print(f"Cabinet v1 {data['export_date']}: {len(data['circuits'])} circuits, {len(data['inputs'])} inputs")
    except (OSError,ValueError) as exc:
        parser.error(str(exc))
