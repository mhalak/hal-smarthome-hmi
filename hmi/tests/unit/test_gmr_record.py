"""Durable manifest and ledger record, including reconstruction after reboot."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

COMP = Path(__file__).resolve().parents[2] / "firmware/components/gmr"

class DurableRecordTests(unittest.TestCase):
    def test_record_roundtrip(self):
        source=r"""
#include "gmr_record.h"
#include <cassert>
#include <cstring>
#include <vector>

static void reseal(std::vector<uint8_t> &b)
{
    uint32_t crc=0xffffffffu;
    for(size_t i=0;i<b.size()-4;i++){
        crc^=b[i];
        for(unsigned j=0;j<8;j++)crc=(crc>>1)^((crc&1)?0xedb88320u:0);
    }
    crc=~crc;
    for(size_t i=0;i<4;i++)b[b.size()-4+i]=static_cast<uint8_t>(crc>>(24-8*i));
}
int main()
{
    gmr_collection_field_t field{};
    std::strcpy(field.id,"temperature");
    std::strcpy(field.unit,"C");
    field.type=GMR_F32;field.read_mask=GMR_LOCAL|GMR_TRANSPORT;
    field.write_mask=GMR_TRANSPORT;field.max_age_ms=1000;
    gmr_collection_meta_def_t md[]={{"floor",GMR_TEXT,true},{"ordinal",GMR_I32,false}};
    gmr_collection_schema_t schema={"climate.zones",1,&field,1,md,2};
    gmr_collection_meta_t meta[2]{};
    std::strcpy(meta[0].id,"floor");meta[0].type=GMR_TEXT;std::strcpy(meta[0].value.text,"ground");
    std::strcpy(meta[1].id,"ordinal");meta[1].type=GMR_I32;meta[1].value.i32=-2;
    gmr_collection_instance_t zones[]={{"b","Bedroom",meta,2},{"a","Kitchen",meta,2}};
    gmr_collection_manifest_entry_t entry={"climate.zones",1,zones,2};
    gmr_collection_manifest_t manifest={1,&entry,1};
    const gmr_ledger_config_t config{4,5,1000,33};
    auto *empty=gmr_ledger_create(&config);assert(empty);
    gmr_descriptor_t descriptors[5]{};size_t n=0;
    gmr_ledger_t *ledger=nullptr;
    assert(gmr_collection_stage(&schema,1,&manifest,empty,&ledger,descriptors,5,&n)==GMR_OK&&n==2);
    gmr_ledger_destroy(empty);
    // Remove b and rename a in a later revision, retaining b's reservation.
    zones[0]=zones[1];std::strcpy(zones[0].label,"Kuhinja \xc5\xa0");
    entry.instance_count=1;manifest.revision=2;
    gmr_ledger_t *next=nullptr;
    assert(gmr_collection_stage(&schema,1,&manifest,ledger,&next,descriptors,5,&n)==GMR_OK&&n==1);
    gmr_ledger_destroy(ledger);ledger=next;
    const auto a=descriptors[0].handle;
    size_t bytes=0;
    assert(gmr_record_encode(&schema,1,&manifest,ledger,nullptr,0,&bytes)==GMR_BUFFER_TOO_SMALL&&bytes>0);
    std::vector<uint8_t> blob(bytes),again(bytes);
    assert(gmr_record_encode(&schema,1,&manifest,ledger,blob.data(),blob.size(),&n)==GMR_OK&&n==bytes);
    // Metadata order cannot change canonical durable bytes.
    auto tmp=meta[0];meta[0]=meta[1];meta[1]=tmp;
    assert(gmr_record_encode(&schema,1,&manifest,ledger,again.data(),again.size(),&n)==GMR_OK&&blob==again);
    gmr_result_t result=GMR_OK;
    auto *record=gmr_record_decode(&schema,1,blob.data(),blob.size(),&result);
    assert(record&&result==GMR_OK);
    const auto *m=gmr_record_manifest(record);const auto *l=gmr_record_ledger(record);
    assert(m->revision==2&&m->entry_count==1&&m->entries[0].instance_count==1);
    const auto &zone=m->entries[0].instances[0];
    assert(!std::strcmp(zone.id,"a")&&!std::strcmp(zone.label,"Kuhinja \xc5\xa0"));
    assert(zone.metadata_count==2&&zone.metadata[1].value.i32==-2);
    gmr_placement_t b{};
    assert(gmr_ledger_find(l,"climate.zones.b.temperature",&b)==GMR_OK&&!b.active);
    assert(gmr_record_descriptors(record,&schema,1,descriptors,5,&n)==GMR_OK&&n==1&&descriptors[0].handle==a);
    auto *r=gmr_create(8);assert(r);
    gmr_dynamic_range_t range{};assert(gmr_ledger_get_range(l,&range)==GMR_OK);
    uint64_t revision=0;
    assert(gmr_replace_dynamic(r,&range,0,descriptors,n,&revision)==GMR_OK);
    gmr_sample_t sample{};
    assert(gmr_read(r,GMR_LOCAL,a,0,&sample)==GMR_OK&&sample.quality==GMR_MISSING);
    assert(gmr_read(r,GMR_LOCAL,b.handle,0,&sample)==GMR_NOT_FOUND);
    gmr_destroy(r);
    assert(!gmr_record_decode(&schema,1,blob.data(),blob.size()-1,&result));
    again=blob;again.back()^=1;
    assert(!gmr_record_decode(&schema,1,again.data(),again.size(),&result));
    // CRC-correct but inconsistent revision and unsupported format.
    again=blob;again[15]^=1;reseal(again);
    assert(!gmr_record_decode(&schema,1,again.data(),again.size(),&result)&&result==GMR_CONFLICT);
    again=blob;again[5]=2;reseal(again);
    assert(!gmr_record_decode(&schema,1,again.data(),again.size(),&result));
    // Reject extra bytes even with a valid outer checksum.
    again=blob;again.insert(again.end()-4,0);reseal(again);
    assert(!gmr_record_decode(&schema,1,again.data(),again.size(),&result));
    // An undersized encoding must not overwrite the caller's buffer.
    again.assign(bytes,0x55);n=0;
    assert(gmr_record_encode(&schema,1,&manifest,ledger,again.data(),bytes-1,&n)==GMR_BUFFER_TOO_SMALL&&n==bytes);
    for(auto byte:again)assert(byte==0x55);
    schema.version=2;
    assert(!gmr_record_decode(&schema,1,blob.data(),blob.size(),&result));
    schema.version=1;
    // A manifest and ledger with different membership/revision cannot be encoded.
    manifest.revision=3;
    n=99;assert(gmr_record_encode(&schema,1,&manifest,ledger,again.data(),again.size(),&n)==GMR_CONFLICT&&n==99);
    manifest.revision=2;std::strcpy(zones[0].id,"b");
    assert(gmr_record_encode(&schema,1,&manifest,ledger,again.data(),again.size(),&n)==GMR_CONFLICT);
    // After reboot, allocation still cannot silently reuse the inactive b slot.
    std::strcpy(zones[0].id,"c");manifest.revision=3;
    next=nullptr;
    assert(gmr_collection_stage(&schema,1,&manifest,l,&next,descriptors,5,&n)==GMR_OK&&n==1);
    assert(descriptors[0].handle!=b.handle&&descriptors[0].handle!=a);
    gmr_ledger_destroy(next);
    gmr_record_destroy(record);gmr_ledger_destroy(ledger);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"record.cpp";exe=p/("record.exe" if os.name=="nt" else "record")
            src.write_text(source,encoding="utf-8")
            cc=shlex.split(os.environ.get("CC","cc"))
            bridge=p/"bridge.c"
            bridge.write_text('#include "gmr_record.h"\nint main(void) { (void)&gmr_record_decode; return 0; }\n',encoding="utf-8")
            subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic","-I",str(COMP/"include"),"-fsyntax-only",str(bridge)],check=True)
            cxx=shlex.split(os.environ.get("CXX","c++"))
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread","-fno-exceptions","-fno-rtti",
                "-I",str(COMP/"include"),str(src),str(COMP/"collections/gmr_record.cpp"),
                str(COMP/"collections/dynamic_collections.cpp"),str(COMP/"src/gmr_ledger.cpp"),str(COMP/"src/gmr.cpp"),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
