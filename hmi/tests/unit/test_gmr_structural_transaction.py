"""GMR structural reservation keeps data path active during durable storage."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

COMP = Path(__file__).resolve().parents[2] / "firmware/components/gmr"

class StructuralTransactionTests(unittest.TestCase):
    def test_reservation(self):
        source=r"""
#include "gmr.h"
#include <cassert>
#include <cstring>
#include <thread>
static gmr_descriptor_t desc(const char *name,gmr_handle_t h)
{
    gmr_descriptor_t d{};
    d.handle=h;d.type=GMR_F32;
    std::strcpy(d.name,name);std::strcpy(d.group,"test");std::strcpy(d.owner,"test");
    d.read_mask=GMR_LOCAL;d.write_mask=GMR_TRANSPORT;
    return d;
}
static uint64_t revision(gmr_t *r)
{
    gmr_versions_t v{};assert(gmr_versions(r,&v)==GMR_OK);return v.revision;
}
int main()
{
    auto *r=gmr_create(8);assert(r);
    const gmr_dynamic_range_t range{4,5,1000,33};
    auto a=desc("climate.a",4),b=desc("climate.b",5),fixed=desc("fixed.a",1);
    gmr_handle_t h=0;uint64_t rev=0;
    assert(gmr_register(r,&fixed,&h)==GMR_OK);
    assert(gmr_replace_dynamic(r,&range,1,&a,1,&rev)==GMR_OK&&rev==2);
    gmr_descriptor_t candidate[]={a,b};
    std::strcpy(candidate[0].display_name,"Renamed");
    gmr_structural_token_t token=0,other=99;
    assert(gmr_prepare_dynamic(r,&range,1,candidate,2,&token)==GMR_CONFLICT&&token==0);
    assert(gmr_prepare_dynamic(r,&range,2,candidate,2,&token)==GMR_OK&&token!=0);
    assert(gmr_prepare_dynamic(r,&range,2,candidate,2,&other)==GMR_CONFLICT&&other==99);
    assert(gmr_register(r,&fixed,&h)==GMR_CONFLICT);
    assert(gmr_replace_dynamic(r,&range,2,nullptr,0,&rev)==GMR_CONFLICT&&rev==2);
    assert(revision(r)==2);
    assert(gmr_find(r,GMR_LOCAL,b.name,&h)==GMR_NOT_FOUND);
    // The prepared candidate is an owned copy, not a borrowed pointer.
    std::strcpy(candidate[0].name,"changed.after.prepare");
    candidate[1].handle=8;
    std::thread producer([&]{
        gmr_sample_t s{};s.type=GMR_F32;s.quality=GMR_VALID;
        s.received_ms=50;s.value.f32=23.5f;
        gmr_update_t u{4,s};
        assert(gmr_write_batch_fenced(r,GMR_TRANSPORT,&u,1,2)==GMR_OK);
        assert(gmr_read(r,GMR_LOCAL,4,50,&s)==GMR_OK&&s.value.f32==23.5f);
        assert(gmr_expire(r,51)==GMR_OK);
    });
    producer.join();
    assert(gmr_commit_dynamic(r,token+1,&rev)==GMR_CONFLICT&&rev==2);
    assert(gmr_commit_dynamic(r,token,&rev)==GMR_OK&&rev==3);
    assert(gmr_abort_dynamic(r,token)==GMR_CONFLICT);
    gmr_sample_t s{};
    assert(gmr_read(r,GMR_LOCAL,4,50,&s)==GMR_OK&&s.value.f32==23.5f);
    assert(gmr_read(r,GMR_LOCAL,5,50,&s)==GMR_OK&&s.quality==GMR_MISSING);
    gmr_descriptor_t d{};
    assert(gmr_describe(r,GMR_LOCAL,4,&d)==GMR_OK&&!std::strcmp(d.display_name,"Renamed"));
    assert(gmr_find(r,GMR_LOCAL,"climate.b",&h)==GMR_OK&&h==5);
    // Abort leaves the old membership and allows subsequent structural edits.
    gmr_structural_token_t next=0;
    assert(gmr_prepare_dynamic(r,&range,3,nullptr,0,&next)==GMR_OK&&next!=token);
    assert(gmr_abort_dynamic(r,token)==GMR_CONFLICT);
    assert(gmr_abort_dynamic(r,next)==GMR_OK&&revision(r)==3);
    assert(gmr_find(r,GMR_LOCAL,"climate.b",&h)==GMR_OK);
    // Commit forces a structural fence even for metadata-only manifest edits.
    gmr_descriptor_t same[]={d,b};
    assert(gmr_prepare_dynamic(r,&range,3,same,2,&next)==GMR_OK);
    assert(gmr_commit_dynamic(r,next,&rev)==GMR_OK&&rev==4);
    gmr_update_t old{4,s};old.sample.type=GMR_F32;
    assert(gmr_write_batch_fenced(r,GMR_TRANSPORT,&old,1,3)==GMR_CONFLICT);
    // Removal then reactivation must start missing and old fenced writes fail.
    assert(gmr_prepare_dynamic(r,&range,4,nullptr,0,&next)==GMR_OK);
    assert(gmr_commit_dynamic(r,next,&rev)==GMR_OK&&rev==5);
    assert(gmr_prepare_dynamic(r,&range,5,same,2,&next)==GMR_OK);
    assert(gmr_commit_dynamic(r,next,&rev)==GMR_OK&&rev==6);
    assert(gmr_read(r,GMR_LOCAL,4,51,&s)==GMR_OK&&s.quality==GMR_MISSING);
    assert(gmr_write_batch_fenced(r,GMR_TRANSPORT,&old,1,4)==GMR_CONFLICT);
    assert(gmr_register(r,&fixed,&h)==GMR_OK&&h==1);
    gmr_destroy(r);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"transaction.cpp";exe=p/("transaction.exe" if os.name=="nt" else "transaction")
            src.write_text(source,encoding="utf-8")
            cc=shlex.split(os.environ.get("CC","cc"))
            bridge=p/"bridge.c"
            bridge.write_text('#include "gmr_management.h"\nint main(void) { (void)&gmr_prepare_dynamic; return 0; }\n',encoding="utf-8")
            subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic","-I",str(COMP/"include"),"-fsyntax-only",str(bridge)],check=True)
            cxx=shlex.split(os.environ.get("CXX","c++"))
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread","-fno-exceptions","-fno-rtti",
                "-I",str(COMP/"include"),str(src),str(COMP/"src/gmr.cpp"),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
