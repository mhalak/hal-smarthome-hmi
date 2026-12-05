"""Read-only, revision-fenced GMR directory pages."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

COMP = Path(__file__).resolve().parents[2] / "firmware/components/gmr"

class DirectoryTests(unittest.TestCase):
    def test_directory_pages(self):
        source=r"""
#include "gmr_registry.h"
#include "gmr_management.h"
#include "gmr_data.h"
#include <cassert>
#include <cstring>
#include <thread>
#include <atomic>

static gmr_descriptor_t descriptor(const char *name,gmr_handle_t h)
{
    gmr_descriptor_t d{};
    std::strcpy(d.name,name);
    std::strcpy(d.group,"climate");
    std::strcpy(d.owner,"climate");
    std::strcpy(d.unit,"C");
    d.handle=h;d.type=GMR_F32;
    d.read_mask=GMR_LOCAL|GMR_TRANSPORT;d.write_mask=GMR_SYSTEM;
    d.max_age_ms=100;return d;
}
int main()
{
    auto *r=gmr_create(12);assert(r);
    auto a=descriptor("climate.kitchen",1),b=descriptor("climate.bedroom",5),secret=descriptor("climate.private",3);
    std::strcpy(a.display_name,"Kitchen");std::strcpy(b.display_name,"Bedroom");
    secret.read_mask=GMR_SYSTEM;
    a.modbus_mapped=true;a.modbus_address=400;a.modbus_words=2;
    gmr_handle_t h=0;
    assert(gmr_register(r,&a,&h)==GMR_OK&&h==1);
    assert(gmr_register(r,&b,&h)==GMR_OK&&h==5);
    assert(gmr_register(r,&secret,&h)==GMR_OK);
    gmr_sample_t s{};s.type=GMR_F32;s.quality=GMR_VALID;s.received_ms=100;s.value.f32=0;
    assert(gmr_write(r,GMR_SYSTEM,1,&s)==GMR_OK);
    gmr_directory_row_t rows[GMR_DIRECTORY_PAGE_MAX]{};
    gmr_directory_page_t page{};
    assert(gmr_directory_page(r,GMR_LOCAL,"climate",GMR_PREFIX,0,nullptr,120,rows,1,&page)==GMR_OK);
    assert(page.total_matches==2&&page.written==1&&page.has_more&&page.next_after==1);
    assert(rows[0].descriptor.handle==1&&rows[0].name_index==1&&rows[0].value_index==2);
    assert(rows[0].descriptor.modbus_address==400&&rows[0].sample.quality==GMR_VALID&&rows[0].sample.value.f32==0);
    assert(rows[0].age_known&&rows[0].age_ms==20);
    const uint64_t rev=page.revision;
    assert(gmr_directory_page(r,GMR_LOCAL,"climate",GMR_PREFIX,1,&rev,120,rows,1,&page)==GMR_OK);
    assert(page.written==1&&!page.has_more&&page.next_after==5);
    assert(rows[0].name_index==9&&rows[0].value_index==10&&rows[0].sample.quality==GMR_MISSING&&!rows[0].age_known);
    assert(gmr_directory_page(r,GMR_LOCAL,"Kitchen",GMR_EXACT,0,&rev,201,rows,2,&page)==GMR_OK);
    assert(page.total_matches==1&&rows[0].sample.quality==GMR_STALE&&rows[0].age_ms==101);
    assert(gmr_directory_page(r,GMR_LOCAL,"",GMR_SUBSTRING,0,&rev,90,rows,2,&page)==GMR_OK);
    assert(page.written==2&&rows[0].age_ms==0);
    assert(gmr_directory_page(r,GMR_LOCAL,"no matches",GMR_SUBSTRING,0,nullptr,120,rows,2,&page)==GMR_OK);
    assert(page.written==0&&page.total_matches==0&&!page.has_more&&page.next_after==0);
    assert(gmr_directory_page(r,GMR_LOCAL,"",GMR_SUBSTRING,1,nullptr,120,rows,1,&page)==GMR_BAD_ARGUMENT);
    assert(gmr_directory_page(r,GMR_LOCAL,"",GMR_SUBSTRING,0,nullptr,120,rows,0,&page)==GMR_BAD_ARGUMENT);
    assert(gmr_directory_page(r,GMR_LOCAL,"",GMR_SUBSTRING,0,nullptr,120,rows,GMR_DIRECTORY_PAGE_MAX+1,&page)==GMR_BAD_ARGUMENT);
    auto d=descriptor("climate.new",8);
    assert(gmr_register(r,&d,&h)==GMR_OK);
    page.written=99;rows[0].name_index=999;
    assert(gmr_directory_page(r,GMR_LOCAL,"",GMR_SUBSTRING,1,&rev,120,rows,2,&page)==GMR_CONFLICT);
    assert(page.written==99&&rows[0].name_index==999);
    // Dynamic entries removed from a collection do not appear in enumeration.
    const gmr_dynamic_range_t range{9,3,1000,33};
    auto zone=descriptor("climate.zones.a.temperature",9);
    zone.modbus_mapped=true;zone.modbus_address=1000;zone.modbus_words=2;
    gmr_versions_t v{};assert(gmr_versions(r,&v)==GMR_OK);
    uint64_t next=0;
    assert(gmr_replace_dynamic(r,&range,v.revision,&zone,1,&next)==GMR_OK);
    assert(gmr_directory_page(r,GMR_LOCAL,"climate.zones.",GMR_PREFIX,0,&next,120,rows,2,&page)==GMR_OK&&page.written==1);
    assert(gmr_replace_dynamic(r,&range,next,nullptr,0,&next)==GMR_OK);
    assert(gmr_directory_page(r,GMR_LOCAL,"climate.zones.",GMR_PREFIX,0,&next,120,rows,2,&page)==GMR_OK&&page.written==0);
    gmr_destroy(r);
    // A page is one atomic sample snapshot, even during concurrent writes.
    r=gmr_create(2);assert(r);
    a=descriptor("climate.a",1);b=descriptor("climate.b",2);
    a.max_age_ms=0;b.max_age_ms=0;
    assert(gmr_register(r,&a,&h)==GMR_OK&&gmr_register(r,&b,&h)==GMR_OK);
    std::atomic<bool> done{false};
    std::thread writer([&]{
        for(uint64_t i=1;i<=2000;i++){
            gmr_update_t u[2]{};
            for(size_t j=0;j<2;j++){
                u[j].handle=static_cast<gmr_handle_t>(j+1);
                u[j].sample.type=GMR_F32;u[j].sample.quality=GMR_VALID;
                u[j].sample.received_ms=i;u[j].sample.value.f32=j?-float(i):float(i);
            }
            assert(gmr_write_batch(r,GMR_SYSTEM,u,2)==GMR_OK);
        }
        done=true;
    });
    do {
        assert(gmr_directory_page(r,GMR_LOCAL,"",GMR_SUBSTRING,0,nullptr,2000,rows,2,&page)==GMR_OK);
        assert(page.written==2&&rows[0].sample.quality==rows[1].sample.quality);
        if(rows[0].sample.quality==GMR_VALID)assert(rows[0].sample.value.f32==-rows[1].sample.value.f32);
    }while(!done);
    writer.join();gmr_destroy(r);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"directory.cpp";exe=p/("directory.exe" if os.name=="nt" else "directory")
            src.write_text(source,encoding="utf-8")
            cc=shlex.split(os.environ.get("CC","cc"))
            bridge=p/"bridge.c"
            bridge.write_text('#include "gmr_registry.h"\nint main(void) { (void)&gmr_directory_page; return 0; }\n',encoding="utf-8")
            subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic","-I",str(COMP/"include"),"-fsyntax-only",str(bridge)],check=True)
            cxx=shlex.split(os.environ.get("CXX","c++"))
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread","-fno-exceptions","-fno-rtti",
                "-I",str(COMP/"include"),str(src),str(COMP/"src/gmr.cpp"),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
