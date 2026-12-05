"""Portable schema/manifest planning and ledger integration, with no live registry writes."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

COMP = Path(__file__).resolve().parents[2] / "firmware/components/gmr"

class CollectionPlanTests(unittest.TestCase):
    def test_collection_contract(self):
        source = r"""
#include "gmr_collections.h"
#include <cassert>
#include <cstring>
#include <limits>
static gmr_collection_field_t field(const char *id,gmr_type_t type)
{
    gmr_collection_field_t f{};std::strcpy(f.id,id);f.type=type;
    f.read_mask=GMR_LOCAL|GMR_TRANSPORT;f.write_mask=GMR_TRANSPORT;
    return f;
}
int main()
{
    gmr_collection_field_t fields[]={field("temperature",GMR_F64),field("humidity",GMR_F32)};
    std::strcpy(fields[0].unit,"C");fields[0].range_enabled=true;fields[0].min=-50;fields[0].max=100;
    gmr_collection_meta_def_t metadata[]={{"floor",GMR_TEXT,true},{"ordinal",GMR_I32,false}};
    gmr_collection_schema_t schemas[]={{"climate.zones",1,fields,2,metadata,2},{"water.leaks",1,fields+1,1,nullptr,0}};
    gmr_collection_meta_t upper{},ground{};
    std::strcpy(upper.id,"floor");upper.type=GMR_TEXT;std::strcpy(upper.value.text,"upper");
    std::strcpy(ground.id,"floor");ground.type=GMR_TEXT;std::strcpy(ground.value.text,"ground");
    gmr_collection_instance_t zones[]={{"z2","Bedroom",&upper,1},{"z1","Kitchen",&ground,1}};
    gmr_collection_instance_t leaks[]={{"l1","Utility",nullptr,0}};
    gmr_collection_manifest_entry_t entries[]={{"climate.zones",1,zones,2},{"water.leaks",1,leaks,1}};
    gmr_collection_manifest_t m{1,entries,2};
    gmr_identity_t out[5]{};
    size_t n=99;
    assert(gmr_collection_plan(schemas,2,&m,nullptr,0,&n)==GMR_BUFFER_TOO_SMALL&&n==5);
    std::strcpy(out[0].name,"sentinel");
    assert(gmr_collection_plan(schemas,2,&m,out,4,&n)==GMR_BUFFER_TOO_SMALL&&n==5);
    assert(!std::strcmp(out[0].name,"sentinel"));
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_OK&&n==5);
    assert(!std::strcmp(out[0].name,"climate.zones.z1.humidity"));
    assert(!std::strcmp(out[1].name,"climate.zones.z1.temperature")&&out[1].type==GMR_F64);
    assert(!std::strcmp(out[4].name,"water.leaks.l1.humidity"));
    gmr_ledger_config_t cfg{20,10,1000,33}; // synthetic range, not a deployed map
    auto *ledger=gmr_ledger_create(&cfg);assert(ledger);
    assert(gmr_ledger_apply(ledger,m.revision,out,n)==GMR_OK);
    gmr_placement_t before{},after{};
    assert(gmr_ledger_find(ledger,out[1].name,&before)==GMR_OK);
    // Typed instance metadata comes from the manifest, types/required keys from schema.
    zones[0].metadata_count=0;n=99;
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_BAD_ARGUMENT&&n==99);
    zones[0].metadata_count=1;upper.type=GMR_I32;
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_TYPE_MISMATCH);
    upper.type=GMR_TEXT;
    std::strcpy(upper.id,"unknown");
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_NOT_FOUND);
    std::strcpy(upper.id,"floor");std::strcpy(upper.value.text,"\xc0\xaf");
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_BAD_ARGUMENT);
    std::strcpy(upper.value.text,"upper");
    gmr_collection_meta_t two[]={upper,upper};
    zones[0].metadata=two;zones[0].metadata_count=2;
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_CONFLICT);
    std::strcpy(two[1].id,"ordinal");two[1].type=GMR_I32;two[1].value.i32=2;
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_OK&&n==5);
    zones[0].metadata=&upper;zones[0].metadata_count=1;
    // Display rename, valid UTF-8, and reorder are not identity changes.
    std::strcpy(zones[1].label,"Kuhinja \xc5\xa0");
    auto tmp=zones[0];zones[0]=zones[1];zones[1]=tmp;
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_OK&&n==5);
    assert(gmr_ledger_apply(ledger,m.revision,out,n)==GMR_OK);
    assert(gmr_ledger_find(ledger,out[1].name,&after)==GMR_OK&&after.handle==before.handle);
    // Remove a zone, preserving other collections and tombstone history.
    entries[0].instance_count=1;m.revision=2;
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_OK&&n==3);
    assert(gmr_ledger_apply(ledger,m.revision,out,n)==GMR_OK);
    assert(gmr_ledger_find(ledger,"climate.zones.z2.temperature",&after)==GMR_OK&&!after.active);
    assert(gmr_ledger_find(ledger,"water.leaks.l1.humidity",&after)==GMR_OK&&after.active);
    // Rejected planning is nonmutating (including the output buffer).
    std::strcpy(out[0].name,"sentinel");n=99;
    entries[0].schema_version=2;
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_CONFLICT&&n==99);
    assert(!std::strcmp(out[0].name,"sentinel")&&gmr_ledger_revision(ledger)==2);
    entries[0].schema_version=1;
    std::strcpy(zones[0].label,"\xc0\xaf"); // overlong UTF-8
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_BAD_ARGUMENT);
    std::strcpy(zones[0].label,"\xed\xa0\x80"); // surrogate
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_BAD_ARGUMENT);
    std::strcpy(zones[0].label,"Kitchen");
    std::strcpy(zones[0].id,"_admin");
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_BAD_ARGUMENT);
    std::strcpy(zones[0].id,"z1");
    std::strcpy(fields[0].id,"_set");
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_BAD_ARGUMENT);
    std::strcpy(fields[0].id,"temperature");
    std::strcpy(schemas[0].id,"climate._zones");
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_BAD_ARGUMENT);
    std::strcpy(schemas[0].id,"climate.zones");
    std::strcpy(zones[0].id,"bad.id");
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_BAD_ARGUMENT);
    std::strcpy(zones[0].id,"z1");
    entries[0].instance_count=2;std::strcpy(zones[1].id,"z1");
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_CONFLICT);
    std::strcpy(zones[1].id,"z2");
    fields[0].write_mask=0x80000000u;
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_BAD_ARGUMENT);
    fields[0].write_mask=GMR_TRANSPORT;
    fields[0].min=std::numeric_limits<double>::quiet_NaN();
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_BAD_ARGUMENT);
    fields[0].min=-50;
    entries[0].instance_count=GMR_MAX_CAPACITY;
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_CAPACITY);
    entries[0].instance_count=0;entries[1].instance_count=0;
    assert(gmr_collection_plan(schemas,2,&m,nullptr,0,&n)==GMR_OK&&n==0);
    m.entry_count=1;
    assert(gmr_collection_plan(schemas,2,&m,out,5,&n)==GMR_BAD_ARGUMENT);
    gmr_ledger_destroy(ledger);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"plan.cpp";exe=p/("plan.exe" if os.name=="nt" else "plan")
            src.write_text(source,encoding="utf-8")
            cc=shlex.split(os.environ.get("CC","cc"))
            bridge=p/"bridge.c";bridge.write_text('#include "gmr_collections.h"\nint main(void) { (void)&gmr_collection_plan; return 0; }\n',encoding="utf-8")
            subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic","-I",str(COMP/"include"),"-fsyntax-only",str(bridge)],check=True)
            cxx=shlex.split(os.environ.get("CXX","c++"))
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic",
                "-fno-exceptions","-fno-rtti","-I",str(COMP/"include"),str(src),
                str(COMP/"collections/dynamic_collections.cpp"),str(COMP/"src/gmr_ledger.cpp"),
                "-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
