"""Atomic dynamic membership and reservation contract, compiled on the host."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

COMP = Path(__file__).resolve().parents[2] / "firmware/components/gmr"


class GmrMembershipTests(unittest.TestCase):
    def test_atomic_membership(self):
        source = r"""
#include "gmr_data.h"
#include "gmr_registry.h"
#include "gmr_management.h"
#include <cassert>
#include <cstring>
#include <atomic>
#include <thread>

static gmr_descriptor_t desc(const char *name,gmr_handle_t h)
{
    gmr_descriptor_t d{};d.handle=h;d.type=GMR_F64;
    std::strcpy(d.name,name);std::strcpy(d.group,"test");std::strcpy(d.owner,"test");
    d.read_mask=GMR_LOCAL|GMR_TRANSPORT;d.write_mask=GMR_TRANSPORT;
    return d;
}
static gmr_descriptor_t mapped(const char *name,gmr_handle_t h,uint16_t address)
{
    auto d=desc(name,h);d.modbus_mapped=true;d.modbus_address=address;d.modbus_words=4;
    return d;
}
static gmr_sample_t sample(double value,uint64_t time)
{
    gmr_sample_t s{};s.type=GMR_F64;s.quality=GMR_VALID;s.received_ms=time;s.value.f64=value;
    return s;
}
static uint64_t rev(gmr_t *r)
{
    gmr_versions_t v{};assert(gmr_versions(r,&v)==GMR_OK);return v.revision;
}
int main()
{
    auto *r=gmr_create(8);assert(r);
    gmr_handle_t h=0;
    auto fixed=mapped("fixed.power",1,10);
    assert(gmr_register(r,&fixed,&h)==GMR_OK&&h==1);
    auto s=sample(42,1);assert(gmr_write(r,GMR_TRANSPORT,1,&s)==GMR_OK);
    const gmr_dynamic_range_t range{4,4,100,33}; // synthetic range
    const gmr_dynamic_range_t collision{1,1,100,33};
    const gmr_dynamic_range_t physical_collision{4,4,8,33};
    const gmr_dynamic_range_t overflow{4,4,65500,33};
    uint64_t result=99;
    assert(gmr_replace_dynamic(r,&collision,rev(r),nullptr,0,&result)==GMR_CONFLICT&&result==99);
    assert(gmr_replace_dynamic(r,&physical_collision,rev(r),nullptr,0,&result)==GMR_CONFLICT);
    assert(gmr_replace_dynamic(r,&overflow,rev(r),nullptr,0,&result)==GMR_BAD_ARGUMENT);
    assert(rev(r)==1);
    gmr_descriptor_t ds[]={mapped("climate.zones.a.temperature",4,100),mapped("climate.zones.b.temperature",5,133)};
    std::strcpy(ds[0].mqtt_topic,"test/a");
    std::strcpy(ds[1].mqtt_topic,"test/b");
    assert(gmr_replace_dynamic(r,&range,0,ds,2,&result)==GMR_CONFLICT&&result==99);
    auto wrong=ds[0];wrong.modbus_address++;
    assert(gmr_replace_dynamic(r,&range,1,&wrong,1,&result)==GMR_BAD_ARGUMENT);
    assert(rev(r)==1);
    assert(gmr_replace_dynamic(r,&range,1,ds,2,&result)==GMR_OK&&result==2);
    gmr_sample_t read{};assert(gmr_read(r,GMR_LOCAL,4,1,&read)==GMR_OK&&read.quality==GMR_MISSING);
    s=sample(21,2);assert(gmr_write(r,GMR_TRANSPORT,4,&s)==GMR_OK);
    s=sample(22,2);assert(gmr_write(r,GMR_TRANSPORT,5,&s)==GMR_OK);
    gmr_versions_t before{};assert(gmr_versions(r,&before)==GMR_OK&&before.count==3);
    assert(gmr_replace_dynamic(r,&range,2,ds,2,&result)==GMR_OK&&result==2);
    // Reorder and display rename preserve live data and sample generation.
    gmr_descriptor_t reordered[]={ds[1],ds[0]};
    std::strcpy(reordered[1].display_name,"Kitchen");
    assert(gmr_replace_dynamic(r,&range,2,reordered,2,&result)==GMR_OK&&result==3);
    gmr_versions_t v{};assert(gmr_versions(r,&v)==GMR_OK&&v.generation==before.generation);
    assert(gmr_read(r,GMR_LOCAL,4,2,&read)==GMR_OK&&read.value.f64==21&&read.received_ms==2);
    gmr_descriptor_t info{};assert(gmr_describe(r,GMR_LOCAL,4,&info)==GMR_OK&&!std::strcmp(info.display_name,"Kitchen"));
    // Duplicate/invalid candidate must not partially remove an existing member.
    gmr_descriptor_t duplicate[]={ds[0],ds[0]};
    assert(gmr_replace_dynamic(r,&range,3,duplicate,2,&result)==GMR_CONFLICT&&result==3);
    auto incompatible=ds[0];incompatible.write_mask=GMR_LOCAL;
    assert(gmr_replace_dynamic(r,&range,3,&incompatible,1,&result)==GMR_CONFLICT);
    assert(gmr_read(r,GMR_LOCAL,5,2,&read)==GMR_OK&&read.value.f64==22);
    assert(rev(r)==3);
    assert(gmr_replace_dynamic(r,&range,3,reordered+1,1,&result)==GMR_OK&&result==4);
    assert(gmr_read(r,GMR_LOCAL,5,2,&read)==GMR_NOT_FOUND);
    assert(gmr_write(r,GMR_TRANSPORT,5,&s)==GMR_NOT_FOUND);
    assert(gmr_find(r,GMR_LOCAL,ds[1].name,&h)==GMR_NOT_FOUND);
    // No reuse of tombstones, reserved empty handles or reserved physical words.
    auto reuse=mapped("climate.zones.c.temperature",5,133);
    assert(gmr_replace_dynamic(r,&range,4,&reuse,1,&result)==GMR_CONFLICT);
    auto relocated=mapped(ds[1].name,6,166);
    assert(gmr_replace_dynamic(r,&range,4,&relocated,1,&result)==GMR_CONFLICT);
    auto alias=desc(ds[1].name,8);
    assert(gmr_register(r,&alias,&h)==GMR_CONFLICT);
    auto static_reserved=desc("fixed.reserved",6);
    assert(gmr_register(r,&static_reserved,&h)==GMR_CONFLICT);
    auto static_words=mapped("fixed.words",8,220);
    assert(gmr_register(r,&static_words,&h)==GMR_CONFLICT);
    auto a=desc("fixed.a",0);auto b=desc("fixed.b",0);auto c=desc("fixed.c",0);
    assert(gmr_register(r,&a,&h)==GMR_OK&&h==2);
    assert(gmr_register(r,&b,&h)==GMR_OK&&h==3);
    assert(gmr_register(r,&c,&h)==GMR_OK&&h==8);
    assert(gmr_replace_dynamic(r,&range,4,ds,2,&result)==GMR_CONFLICT); // stale structural CAS
    assert(gmr_replace_dynamic(r,&range,rev(r),reordered,2,&result)==GMR_OK);
    assert(gmr_read(r,GMR_LOCAL,5,2,&read)==GMR_OK&&read.quality==GMR_MISSING);
    assert(gmr_read(r,GMR_LOCAL,1,2,&read)==GMR_OK&&read.value.f64==42);
    // Concurrent producer retains latest sample while management toggles another member.
    std::atomic<bool> done{false};
    std::thread producer([&]{
        for(uint64_t i=3;i<503;i++){const auto update=sample(double(i),i);assert(gmr_write(r,GMR_TRANSPORT,4,&update)==GMR_OK);}
        done=true;
    });
    std::thread observer([&]{
        do {
            gmr_sample_t snapshot[2]{};gmr_handle_t handles[]={1,4};
            assert(gmr_read_batch(r,GMR_LOCAL,handles,2,502,snapshot,nullptr)==GMR_OK);
            assert(snapshot[0].quality==GMR_VALID&&snapshot[0].value.f64==42);
            assert(snapshot[1].quality==GMR_VALID);
        }while(!done);
    });
    for(int i=0;i<200;i++){
        assert(gmr_replace_dynamic(r,&range,rev(r),reordered+1,1,&result)==GMR_OK);
        assert(gmr_replace_dynamic(r,&range,rev(r),reordered,2,&result)==GMR_OK);
    }
    producer.join();observer.join();
    assert(gmr_read(r,GMR_LOCAL,4,502,&read)==GMR_OK&&read.value.f64==502&&read.received_ms==502);
    assert(gmr_replace_dynamic(r,&range,rev(r),nullptr,0,&result)==GMR_OK);
    assert(gmr_read(r,GMR_LOCAL,4,502,&read)==GMR_NOT_FOUND);
    assert(gmr_read(r,GMR_LOCAL,1,502,&read)==GMR_OK&&read.value.f64==42);
    // A paginated directory observer must never see half of a replacement.
    std::atomic<bool> stop{false};
    std::thread directory_reader([&]{
        do {
            gmr_handle_t found[4]{};size_t n=0;
            assert(gmr_search(r,GMR_LOCAL,"climate.zones.",GMR_PREFIX,0,found,4,&n)==GMR_OK);
            assert(n==0|| (n==2&&found[0]==4&&found[1]==5));
        }while(!stop);
    });
    for(int i=0;i<200;i++){
        assert(gmr_replace_dynamic(r,&range,rev(r),reordered,2,&result)==GMR_OK);
        assert(gmr_replace_dynamic(r,&range,rev(r),nullptr,0,&result)==GMR_OK);
    }
    stop=true;directory_reader.join();
    gmr_destroy(r);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"membership.cpp";exe=p/("membership.exe" if os.name=="nt" else "membership")
            src.write_text(source,encoding="utf-8")
            cc=shlex.split(os.environ.get("CC","cc"))
            bridge=p/"bridge.c"
            bridge.write_text('#include "gmr_management.h"\nint main(void) { (void)&gmr_replace_dynamic; return 0; }\n',encoding="utf-8")
            subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic","-I",str(COMP/"include"),"-fsyntax-only",str(bridge)],check=True)
            cxx=shlex.split(os.environ.get("CXX","c++"))
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread",
                "-fno-exceptions","-fno-rtti","-I",str(COMP/"include"),str(src),
                str(COMP/"src/gmr.cpp"),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
