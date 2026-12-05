"""Stage collection manifests without touching the live ledger or registry."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

COMP = Path(__file__).resolve().parents[2] / "firmware/components/gmr"


class GmrCollectionStagingTests(unittest.TestCase):
    def test_collection_staging(self):
        source = r"""
#include "gmr_collections.h"
#include <cassert>
#include <cstring>
#include <vector>

static gmr_collection_field_t field(const char *id,gmr_type_t type)
{
    gmr_collection_field_t f{};std::strcpy(f.id,id);f.type=type;
    f.read_mask=GMR_LOCAL|GMR_TRANSPORT;f.write_mask=GMR_TRANSPORT;
    return f;
}
static std::vector<uint8_t> snapshot(const gmr_ledger_t *ledger)
{
    std::vector<uint8_t> bytes(gmr_ledger_encoded_size(ledger));size_t n=0;
    assert(gmr_ledger_encode(ledger,bytes.data(),bytes.size(),&n)==GMR_OK&&n==bytes.size());
    return bytes;
}
int main()
{
    const gmr_ledger_config_t cfg{4,6,100,33}; // synthetic range
    auto *active=gmr_ledger_create(&cfg);assert(active);
    gmr_collection_field_t fields[]={field("temperature",GMR_F64),field("label",GMR_TEXT)};
    std::strcpy(fields[0].unit,"C");fields[0].max_age_ms=5000;
    fields[0].range_enabled=true;fields[0].min=-50;fields[0].max=100;
    const gmr_collection_schema_t schemas[]={{"climate.zones",1,fields,2,nullptr,0}};
    gmr_collection_instance_t zones[]={{"z2","Bedroom",nullptr,0},{"z1","Kitchen",nullptr,0}};
    gmr_collection_manifest_entry_t entry{"climate.zones",1,zones,2};
    gmr_collection_manifest_t m{1,&entry,1};
    const auto original=snapshot(active);
    gmr_descriptor_t descriptors[6]{};std::strcpy(descriptors[0].name,"sentinel");
    gmr_ledger_t *candidate=nullptr;size_t n=99;
    assert(gmr_collection_stage(schemas,1,&m,active,&candidate,nullptr,0,&n)==GMR_BUFFER_TOO_SMALL&&n==4&&!candidate);
    assert(gmr_collection_stage(schemas,1,&m,active,&candidate,descriptors,3,&n)==GMR_BUFFER_TOO_SMALL);
    assert(!std::strcmp(descriptors[0].name,"sentinel")&&snapshot(active)==original);
    assert(gmr_collection_stage(schemas,1,&m,active,&candidate,descriptors,6,&n)==GMR_OK&&n==4&&candidate);
    assert(snapshot(active)==original&&gmr_ledger_revision(candidate)==1);
    // Canonical allocation sorted by name; materialized descriptors sorted by handle.
    assert(descriptors[0].handle==4&&!std::strcmp(descriptors[0].name,"climate.zones.z1.label"));
    assert(descriptors[0].type==GMR_TEXT&&!descriptors[0].modbus_mapped&&descriptors[0].modbus_words==0&&descriptors[0].modbus_address==0);
    const auto first=descriptors[1];
    assert(first.handle==5&&!std::strcmp(first.name,"climate.zones.z1.temperature"));
    assert(!std::strcmp(first.display_name,"Kitchen / temperature"));
    assert(!std::strcmp(first.unit,"C")&&!std::strcmp(first.group,"climate.zones")&&!std::strcmp(first.owner,"climate.zones"));
    assert(first.read_mask==(GMR_LOCAL|GMR_TRANSPORT)&&first.write_mask==GMR_TRANSPORT);
    assert(first.max_age_ms==5000&&first.range_enabled&&first.min==-50&&first.max==100);
    assert(first.modbus_mapped&&first.modbus_address==133&&first.modbus_words==4&&!first.mqtt_topic[0]);
    // The same GMR activation API accepts the staged descriptors.
    auto *r=gmr_create(12);assert(r);const gmr_dynamic_range_t range{4,6,100,33};
    uint64_t revision=0;
    gmr_dynamic_range_t actual{};
    assert(gmr_ledger_get_range(candidate,&actual)==GMR_OK&&actual.first_handle==4&&actual.slots==6&&actual.base_address==100&&actual.stride_words==33);
    const gmr_reserved_range_t safe[]={{1,3,10,90},{10,3,298,1}};
    const gmr_reserved_range_t collide[]={{0,0,297,1}};
    const gmr_reserved_range_t bad_handle[]={{9,1,0,0}};
    const gmr_reserved_range_t wrap[]={{0,0,65535,2}};
    assert(gmr_collection_check_reservation(candidate,12,safe,2)==GMR_OK);
    assert(gmr_collection_check_reservation(candidate,12,collide,1)==GMR_CONFLICT);
    assert(gmr_collection_check_reservation(candidate,12,bad_handle,1)==GMR_CONFLICT);
    assert(gmr_collection_check_reservation(candidate,12,wrap,1)==GMR_BAD_ARGUMENT);
    assert(gmr_collection_check_reservation(candidate,8,nullptr,0)==GMR_CAPACITY);
    assert(gmr_validate_dynamic(r,&range,0,descriptors,n)==GMR_OK);
    gmr_versions_t versions{};
    assert(gmr_versions(r,&versions)==GMR_OK&&versions.revision==0&&versions.count==0);
    auto *conflicting=gmr_create(12);assert(conflicting);
    gmr_descriptor_t collision{};std::strcpy(collision.name,"static.value");
    std::strcpy(collision.group,"static");std::strcpy(collision.owner,"static");
    collision.type=GMR_BOOL;collision.handle=1;collision.read_mask=GMR_LOCAL;
    collision.modbus_mapped=true;collision.modbus_address=297;collision.modbus_words=1;
    gmr_handle_t h=0;assert(gmr_register(conflicting,&collision,&h)==GMR_OK);
    assert(gmr_validate_dynamic(conflicting,&range,1,descriptors,n)==GMR_CONFLICT);
    assert(gmr_versions(conflicting,&versions)==GMR_OK&&versions.revision==1&&versions.count==1);
    gmr_destroy(conflicting);
    assert(gmr_replace_dynamic(r,&range,0,descriptors,n,&revision)==GMR_OK);
    gmr_sample_t value{};value.type=GMR_F64;value.quality=GMR_VALID;value.value.f64=21.5;value.received_ms=10;
    assert(gmr_write(r,GMR_TRANSPORT,first.handle,&value)==GMR_OK);
    gmr_ledger_destroy(active);active=candidate;candidate=nullptr;
    auto saved=snapshot(active);
    assert(gmr_collection_stage(schemas,1,&m,active,&candidate,descriptors,6,&n)==GMR_CONFLICT);
    m.revision=2;
    // Rename, remove z2 and add z3, preserving existing slot and samples.
    std::strcpy(zones[0].id,"z3");std::strcpy(zones[0].label,"Cinema");
    std::strcpy(zones[1].label,"Kuhinja \xc5\xa0");
    assert(gmr_collection_stage(schemas,1,&m,active,&candidate,descriptors,6,&n)==GMR_OK&&n==4);
    assert(snapshot(active)==saved);
    assert(descriptors[1].handle==first.handle&&descriptors[1].modbus_address==first.modbus_address);
    assert(!std::strcmp(descriptors[1].display_name,"Kuhinja \xc5\xa0 / temperature"));
    gmr_placement_t gone{};assert(gmr_ledger_find(candidate,"climate.zones.z2.temperature",&gone)==GMR_OK&&!gone.active);
    assert(gmr_replace_dynamic(r,&range,revision,descriptors,n,&revision)==GMR_OK);
    gmr_sample_t read{};assert(gmr_read(r,GMR_LOCAL,first.handle,10,&read)==GMR_OK&&read.quality==GMR_VALID&&read.value.f64==21.5);
    assert(gmr_read(r,GMR_LOCAL,gone.handle,10,&read)==GMR_NOT_FOUND);
    gmr_ledger_destroy(active);active=candidate;candidate=nullptr;saved=snapshot(active);
    // All six ever-used slots allocated. A new identity cannot reuse tombstones.
    m.revision=3;std::strcpy(zones[0].id,"z4");n=99;
    std::strcpy(descriptors[0].name,"sentinel");
    assert(gmr_collection_stage(schemas,1,&m,active,&candidate,descriptors,6,&n)==GMR_CAPACITY);
    assert(!candidate&&n==99&&!std::strcmp(descriptors[0].name,"sentinel")&&snapshot(active)==saved);
    std::strcpy(zones[0].id,"z3");
    std::memset(zones[0].label,'x',sizeof zones[0].label-1);zones[0].label[sizeof zones[0].label-1]=0;
    assert(gmr_collection_stage(schemas,1,&m,active,&candidate,descriptors,6,&n)==GMR_INVALID_VALUE);
    assert(!candidate&&n==99&&snapshot(active)==saved);
    std::strcpy(zones[0].label,"Cinema");
    m.revision=1;assert(gmr_collection_stage(schemas,1,&m,active,&candidate,descriptors,6,&n)==GMR_OUT_OF_ORDER);
    // An empty complete manifest stages removal of all active identities.
    m.revision=3;entry.instance_count=0;entry.instances=nullptr;
    assert(gmr_collection_stage(schemas,1,&m,active,&candidate,nullptr,0,&n)==GMR_OK&&n==0);
    assert(gmr_ledger_used(candidate)==6&&snapshot(active)==saved);
    assert(gmr_replace_dynamic(r,&range,revision,nullptr,0,&revision)==GMR_OK);
    assert(gmr_read(r,GMR_LOCAL,first.handle,10,&read)==GMR_NOT_FOUND);
    gmr_ledger_destroy(candidate);gmr_ledger_destroy(active);gmr_destroy(r);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"stage.cpp";exe=p/("stage.exe" if os.name=="nt" else "stage")
            src.write_text(source,encoding="utf-8")
            cc=shlex.split(os.environ.get("CC","cc"))
            bridge=p/"bridge.c"
            bridge.write_text('#include "gmr_collections.h"\nint main(void) { (void)&gmr_collection_stage; return 0; }\n',encoding="utf-8")
            subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic","-I",str(COMP/"include"),"-fsyntax-only",str(bridge)],check=True)
            cxx=shlex.split(os.environ.get("CXX","c++"))
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread",
                "-fno-exceptions","-fno-rtti","-I",str(COMP/"include"),str(src),
                str(COMP/"collections/dynamic_collections.cpp"),str(COMP/"src/gmr_ledger.cpp"),
                str(COMP/"src/gmr.cpp"),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
