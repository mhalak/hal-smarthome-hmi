"""Stable address ledger: allocation, tombstones, atomic manifests and persistence."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

COMP = Path(__file__).resolve().parents[2] / "firmware/components/gmr"


class GmrLedgerTests(unittest.TestCase):
    def test_address_ledger(self):
        source = r"""
#include "gmr_ledger.h"
#include <cassert>
#include <cstring>
#include <vector>

static gmr_identity_t id(const char *name,gmr_type_t type)
{
    gmr_identity_t x{};
    std::strcpy(x.name,name);x.type=type;return x;
}
int main()
{
    // All numbers are synthetic test ranges, never a production assignment.
    gmr_ledger_config_t cfg{20,4,10000,33};
    auto *l=gmr_ledger_create(&cfg);assert(l);
    auto invalid=cfg;invalid.base_address=65500;
    assert(!gmr_ledger_create(&invalid));
    invalid=cfg;invalid.first_handle=511;
    assert(!gmr_ledger_create(&invalid));
    invalid=cfg;invalid.stride_words=4;
    assert(!gmr_ledger_create(&invalid));
    gmr_identity_t first[]={id("climate.zones.master.temperature",GMR_F32),
                             id("climate.zones.kitchen.temperature",GMR_F32)};
    auto reserved=id("_dir",GMR_TEXT);
    assert(gmr_ledger_apply(l,1,&reserved,1)==GMR_BAD_ARGUMENT);
    reserved=id("climate.zones._admin.temperature",GMR_F32);
    assert(gmr_ledger_apply(l,1,&reserved,1)==GMR_BAD_ARGUMENT);
    assert(gmr_ledger_revision(l)==0&&gmr_ledger_used(l)==0);
    assert(gmr_ledger_apply(l,1,first,2)==GMR_OK);
    gmr_placement_t k{},m{},z{};
    assert(gmr_ledger_find(l,first[1].name,&k)==GMR_OK);
    assert(gmr_ledger_find(l,first[0].name,&m)==GMR_OK);
    assert(k.active && k.handle==20 && k.address==10000 && k.words==2);
    assert(m.active && m.handle==21 && m.address==10033 && m.words==2);
    assert(k.name_index==39 && k.value_index==40);
    auto *other=gmr_ledger_create(&cfg);assert(other);
    gmr_identity_t reverse[]={first[1],first[0]};
    assert(gmr_ledger_apply(other,1,reverse,2)==GMR_OK);
    assert(gmr_ledger_find(other,first[1].name,&z)==GMR_OK && z.address==k.address);
    gmr_ledger_destroy(other);
    assert(gmr_ledger_apply(l,1,reverse,2)==GMR_OK); // same revision, identical membership
    assert(gmr_ledger_apply(l,1,first,1)==GMR_CONFLICT);
    gmr_identity_t second[]={first[0],id("climate.zones.zone_b.temperature",GMR_F64)};
    assert(gmr_ledger_apply(l,2,second,2)==GMR_OK);
    assert(gmr_ledger_find(l,first[1].name,&z)==GMR_OK && !z.active && z.address==k.address);
    assert(gmr_ledger_find(l,second[1].name,&z)==GMR_OK && z.active && z.handle==22 && z.words==4);
    assert(gmr_ledger_find(l,first[0].name,&z)==GMR_OK && z.address==m.address);
    assert(gmr_ledger_apply(l,1,first,2)==GMR_OUT_OF_ORDER);
    gmr_identity_t duplicate[]={second[0],second[0]};
    assert(gmr_ledger_apply(l,3,duplicate,2)==GMR_CONFLICT);
    auto wrong=second[0];wrong.type=GMR_BOOL;
    assert(gmr_ledger_apply(l,3,&wrong,1)==GMR_CONFLICT);
    assert(gmr_ledger_revision(l)==2);
    gmr_identity_t third[]={first[1],first[0],second[1],id("climate.zones.zone_b.label",GMR_TEXT)};
    assert(gmr_ledger_apply(l,3,third,4)==GMR_OK);
    assert(gmr_ledger_find(l,first[1].name,&z)==GMR_OK && z.active && z.handle==k.handle);
    assert(gmr_ledger_find(l,third[3].name,&z)==GMR_OK && z.words==33 && z.handle==23);
    auto excess=id("climate.zones.new.temperature",GMR_F32);
    assert(gmr_ledger_apply(l,4,&excess,1)==GMR_CAPACITY);
    assert(gmr_ledger_revision(l)==3);
    assert(gmr_ledger_apply(l,4,nullptr,0)==GMR_OK); // tombstone all
    assert(gmr_ledger_apply(l,5,&excess,1)==GMR_CAPACITY); // no silent reuse
    assert(gmr_ledger_apply(l,5,third,4)==GMR_OK); // same identity can return
    const auto bytes=gmr_ledger_encoded_size(l);assert(bytes>0);
    std::vector<uint8_t> blob(bytes),small(bytes-1);
    size_t written=0;
    assert(gmr_ledger_encode(l,small.data(),small.size(),&written)==GMR_BUFFER_TOO_SMALL && written==bytes);
    assert(gmr_ledger_encode(l,blob.data(),blob.size(),&written)==GMR_OK && written==bytes);
    gmr_result_t result=GMR_OK;
    auto *restored=gmr_ledger_decode(blob.data(),blob.size(),&result);
    assert(restored && result==GMR_OK && gmr_ledger_revision(restored)==5);
    assert(gmr_ledger_find(restored,first[1].name,&z)==GMR_OK && z.active && z.address==k.address);
    std::vector<uint8_t> roundtrip(bytes);
    assert(gmr_ledger_encode(restored,roundtrip.data(),bytes,&written)==GMR_OK && roundtrip==blob);
    assert(gmr_ledger_apply(restored,6,&excess,1)==GMR_CAPACITY);
    assert(!gmr_ledger_decode(blob.data(),blob.size()-1,&result));
    blob.back()^=1;
    assert(!gmr_ledger_decode(blob.data(),blob.size(),&result));
    gmr_ledger_destroy(restored);gmr_ledger_destroy(l);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)
            (p / "test.cpp").write_text(source, encoding="utf-8")
            exe = p / ("test.exe" if os.name == "nt" else "test")
            subprocess.run(shlex.split(os.environ.get("CXX","c++")) + [
                "-std=c++17","-Wall","-Wextra","-Werror","-pedantic",
                "-fno-exceptions","-fno-rtti","-I",str(COMP/"include"),
                str(p/"test.cpp"),str(COMP/"src/gmr_ledger.cpp"),"-o",str(exe)
            ],check=True)
            subprocess.run([str(exe)],check=True)
