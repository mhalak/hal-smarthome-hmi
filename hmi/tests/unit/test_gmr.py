"""Host contract and concurrency tests for the Global Memory Register."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

COMP = Path(__file__).resolve().parents[2] / "firmware/components/gmr"

class GmrTests(unittest.TestCase):
    def test_core_contract(self):
        source = r"""
#include "gmr_data.h"
#include "gmr_registry.h"
#include "gmr_management.h"
#include <cassert>
#include <cmath>
#include <cstring>
#include <thread>
#include <atomic>

static gmr_descriptor_t descriptor(const char *name, gmr_type_t type, gmr_handle_t slot=0)
{
    gmr_descriptor_t d{};
    d.handle=slot;
    std::strcpy(d.name,name);
    std::strcpy(d.group,"energy");
    std::strcpy(d.owner,"energy");
    d.type=type;
    d.read_mask=GMR_LOCAL|GMR_TRANSPORT|GMR_SIMULATOR;
    d.write_mask=GMR_TRANSPORT|GMR_SIMULATOR;
    return d;
}
static gmr_sample_t number(double x,uint64_t t=10)
{
    gmr_sample_t s{};
    s.type=GMR_F64;s.quality=GMR_VALID;s.value.f64=x;s.received_ms=t;
    return s;
}
static gmr_handle_t add(gmr_t *r,gmr_descriptor_t d)
{
    gmr_handle_t h=0;
    assert(gmr_register(r,&d,&h)==GMR_OK && h);
    return h;
}
extern "C" int check_c_header(gmr_t *r);
int main()
{
    assert(!gmr_create(0));
    assert(!gmr_create(GMR_MAX_CAPACITY+1));
    gmr_t *r=gmr_create(8);
    assert(r && gmr_storage_bytes(8)>0);
    auto a=descriptor("energy.pv_power",GMR_F64,3);
    std::strcpy(a.display_name,"Solar PV");
    std::strcpy(a.unit,"W");
    a.range_enabled=true;a.min=0;a.max=1000000;a.max_age_ms=100;
    a.modbus_mapped=true;a.modbus_address=100;a.modbus_words=4;
    std::strcpy(a.mqtt_topic,"hmi/energy/pv_power");
    const auto h=add(r,a);
    assert(h==3);
    gmr_versions_t v{};
    assert(gmr_versions(r,&v)==GMR_OK && v.revision==1 && v.generation==0 && v.count==1);
    auto same=a;same.handle=0;assert(add(r,same)==h);
    same.max=1;gmr_handle_t bad=0;assert(gmr_register(r,&same,&bad)==GMR_CONFLICT);
    auto grid=descriptor("energy.grid_power",GMR_F64,1);
    grid.modbus_mapped=true;grid.modbus_address=103;grid.modbus_words=4;
    assert(gmr_register(r,&grid,&bad)==GMR_CONFLICT);
    grid.modbus_address=104;
    const auto g=add(r,grid);
    assert(g==1);
    auto name_collision=descriptor("energy.other",GMR_F64,3);
    assert(gmr_register(r,&name_collision,&bad)==GMR_CONFLICT);
    auto topic_collision=descriptor("energy.other",GMR_F64);
    std::strcpy(topic_collision.mqtt_topic,a.mqtt_topic);
    assert(gmr_register(r,&topic_collision,&bad)==GMR_CONFLICT);
    auto secret=descriptor("system.private",GMR_BOOL,8);
    secret.read_mask=secret.write_mask=GMR_LOCAL;
    const auto sh=add(r,secret);
    assert(gmr_find(r,GMR_TRANSPORT,"system.private",&bad)==GMR_DENIED);
    assert(gmr_find(r,GMR_LOCAL,"energy.pv_power",&bad)==GMR_OK && bad==h);
    assert(gmr_find(r,GMR_LOCAL,"energy.unknown",&bad)==GMR_NOT_FOUND);
    gmr_descriptor_t copied{};
    assert(gmr_describe(r,GMR_LOCAL,h,&copied)==GMR_OK);
    assert(copied.handle==h && copied.modbus_address==100);
    copied.name[0]='X';
    assert(gmr_find(r,GMR_LOCAL,"energy.pv_power",&bad)==GMR_OK);
    gmr_handle_t found[8]{};size_t n=0;
    assert(gmr_search(r,GMR_LOCAL,"energy.",GMR_PREFIX,0,found,8,&n)==GMR_OK && n==2 && found[0]==g && found[1]==h);
    assert(gmr_search(r,GMR_LOCAL,"SOLAR",GMR_SUBSTRING,0,found,8,&n)==GMR_OK && n==1 && found[0]==h);
    assert(gmr_search(r,GMR_TRANSPORT,"",GMR_SUBSTRING,0,found,1,&n)==GMR_OK && n==1 && found[0]==g);
    assert(gmr_search(r,GMR_TRANSPORT,"",GMR_SUBSTRING,g,found,8,&n)==GMR_OK && n==1 && found[0]==h);
    gmr_logical_t logical{};
    assert(gmr_read_logical(r,GMR_LOCAL,5,0,&logical)==GMR_OK && logical.is_name && !std::strcmp(logical.name,a.name));
    assert(gmr_read_logical(r,GMR_LOCAL,6,0,&logical)==GMR_OK && !logical.is_name && logical.sample.quality==GMR_MISSING);
    auto zero=number(0);
    assert(gmr_write_logical(r,GMR_TRANSPORT,5,&zero)==GMR_DENIED);
    assert(gmr_write_logical(r,GMR_LOCAL,6,&zero)==GMR_DENIED);
    assert(gmr_write_logical(r,GMR_TRANSPORT,6,&zero)==GMR_OK);
    gmr_sample_t read{};
    assert(gmr_read(r,GMR_LOCAL,h,10,&read)==GMR_OK && read.quality==GMR_VALID && read.value.f64==0);
    assert(gmr_versions(r,&v)==GMR_OK && v.revision==3 && v.generation==1);
    assert(gmr_write(r,GMR_TRANSPORT,h,&zero)==GMR_OK);
    assert(gmr_versions(r,&v)==GMR_OK && v.generation==1);
    auto invalid=number(NAN,11);
    assert(gmr_write(r,GMR_TRANSPORT,h,&invalid)==GMR_INVALID_VALUE);
    invalid=number(-1,11);
    assert(gmr_write(r,GMR_TRANSPORT,h,&invalid)==GMR_INVALID_VALUE);
    invalid=zero;invalid.type=GMR_BOOL;
    assert(gmr_write(r,GMR_TRANSPORT,h,&invalid)==GMR_TYPE_MISMATCH);
    auto older=number(1,9);
    assert(gmr_write(r,GMR_TRANSPORT,h,&older)==GMR_OUT_OF_ORDER);
    auto negative=number(-1200,12);
    gmr_update_t batch[]={{h,number(1200,12)},{g,negative},{sh,negative}};
    assert(gmr_write_batch(r,GMR_TRANSPORT,batch,3)==GMR_DENIED);
    assert(gmr_read(r,GMR_LOCAL,h,12,&read)==GMR_OK && read.value.f64==0);
    assert(gmr_write_batch(r,GMR_TRANSPORT,batch,2)==GMR_OK);
    assert(gmr_versions(r,&v)==GMR_OK && v.revision==3 && v.generation==2);
    batch[1].handle=h;
    assert(gmr_write_batch(r,GMR_TRANSPORT,batch,2)==GMR_CONFLICT);
    gmr_handle_t handles[]={h,g};
    gmr_sample_t samples[2]{};
    assert(gmr_read_batch(r,GMR_LOCAL,handles,2,12,samples,&v)==GMR_OK);
    assert(samples[0].value.f64==1200 && samples[1].value.f64==-1200 && v.generation==2);
    uint64_t through=0;
    assert(gmr_changes_since(r,GMR_LOCAL,0,found,1,&n,&through)==GMR_BUFFER_TOO_SMALL && n==2);
    assert(gmr_changes_since(r,GMR_LOCAL,0,found,8,&n,&through)==GMR_OK && n==2 && through==2);
    // A caller can capture its time just before another task commits a sample.
    assert(gmr_expire(r,11)==GMR_OK);
    assert(gmr_read(r,GMR_LOCAL,h,11,&read)==GMR_OK && read.quality==GMR_VALID);
    assert(gmr_expire(r,113)==GMR_OK);
    assert(gmr_read(r,GMR_LOCAL,h,113,&read)==GMR_OK && read.quality==GMR_STALE && read.value.f64==0);
    assert(gmr_changes_since(r,GMR_LOCAL,through,found,8,&n,&through)==GMR_OK && n==1 && found[0]==h);
    assert(gmr_read(r,GMR_LOCAL,g,113,&read)==GMR_OK && read.quality==GMR_VALID);
    auto text=descriptor("climate.zone_name",GMR_TEXT);
    text.write_mask=GMR_LOCAL;
    const auto th=add(r,text);
    gmr_sample_t ts{};ts.type=GMR_TEXT;ts.quality=GMR_VALID;ts.received_ms=114;
    std::strcpy(ts.value.text,"Kitchen");
    assert(gmr_write(r,GMR_LOCAL,th,&ts)==GMR_OK);
    std::memset(ts.value.text,'x',sizeof ts.value.text);
    assert(gmr_write(r,GMR_LOCAL,th,&ts)==GMR_INVALID_VALUE);
    assert(gmr_read(r,GMR_LOCAL,th,114,&read)==GMR_OK && !std::strcmp(read.value.text,"Kitchen"));
    assert(check_c_header(r)==1);
    auto malformed=descriptor("_dir",GMR_F32);
    assert(gmr_register(r,&malformed,&bad)==GMR_BAD_ARGUMENT);
    malformed=descriptor("climate._zone.temperature",GMR_F32);
    assert(gmr_register(r,&malformed,&bad)==GMR_BAD_ARGUMENT);
    malformed=descriptor("climate..zone",GMR_F32);
    assert(gmr_register(r,&malformed,&bad)==GMR_BAD_ARGUMENT);
    malformed=descriptor("climate.zone",GMR_F32);
    std::memset(malformed.name,'x',sizeof malformed.name);
    assert(gmr_register(r,&malformed,&bad)==GMR_BAD_ARGUMENT);
    malformed=descriptor("climate.zone",GMR_F32);
    malformed.modbus_mapped=true;malformed.modbus_address=65535;malformed.modbus_words=2;
    assert(gmr_register(r,&malformed,&bad)==GMR_BAD_ARGUMENT);
    malformed=descriptor("climate.zone",GMR_F32);
    std::strcpy(malformed.mqtt_topic,"hmi/#");
    assert(gmr_register(r,&malformed,&bad)==GMR_BAD_ARGUMENT);
    assert(gmr_read_logical(r,GMR_LOCAL,0,114,&logical)==GMR_BAD_ARGUMENT);
    assert(gmr_read_logical(r,GMR_LOCAL,UINT32_MAX,114,&logical)==GMR_NOT_FOUND);
    assert(gmr_write(r,static_cast<gmr_actor_t>(GMR_LOCAL|GMR_TRANSPORT),h,&zero)==GMR_BAD_ARGUMENT);
    for(int i=0;i<4;i++){char name[32];name[0]=0;std::strcpy(name,"energy.extra");name[12]='0'+i;name[13]=0;add(r,descriptor(name,GMR_BOOL));}
    auto full=descriptor("energy.full",GMR_BOOL);
    assert(gmr_register(r,&full,&bad)==GMR_CAPACITY);
    gmr_destroy(r);

    // Explicit slots preserve logical identity regardless of initialization order.
    r=gmr_create(8);
    assert(add(r,grid)==g && add(r,a)==h);
    assert(gmr_read_logical(r,GMR_LOCAL,5,0,&logical)==GMR_OK && !std::strcmp(logical.name,a.name));
    gmr_destroy(r);

    // Independent reader/writer threads must never observe a partially committed batch.
    r=gmr_create(2);
    auto x=add(r,descriptor("test.x",GMR_F64,1));
    auto y=add(r,descriptor("test.y",GMR_F64,2));
    std::atomic<bool> done{false};
    std::thread writer([&]{
        for(uint64_t i=1;i<=2000;i++){
            gmr_update_t updates[]={{x,number(double(i),i)},{y,number(-double(i),i)}};
            assert(gmr_write_batch(r,GMR_TRANSPORT,updates,2)==GMR_OK);
        }
        done=true;
    });
    std::thread reader([&]{
        gmr_handle_t hh[]={x,y};
        do {
            gmr_sample_t ss[2]{};
            assert(gmr_read_batch(r,GMR_LOCAL,hh,2,2000,ss,nullptr)==GMR_OK);
            assert(ss[0].quality==ss[1].quality);
            if(ss[0].quality==GMR_VALID)assert(ss[0].value.f64==-ss[1].value.f64);
        }while(!done);
    });
    writer.join();reader.join();
    gmr_destroy(r);
}
"""
        c_source = r"""
#include "gmr.h"
int check_c_header(gmr_t *r) {
    gmr_versions_t v = {0};
    return gmr_versions(r, &v) == GMR_OK && v.count >= 1;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)
            (p/"test.cpp").write_text(source,encoding="utf-8")
            (p/"bridge.c").write_text(c_source,encoding="utf-8")
            cc=shlex.split(os.environ.get("CC","cc"))
            cxx=shlex.split(os.environ.get("CXX","c++"))
            subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic",
                "-I",str(COMP/"include"),"-c",str(p/"bridge.c"),"-o",str(p/"bridge.o")],check=True)
            exe=p/("test.exe" if os.name=="nt" else "test")
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread",
                "-fno-exceptions","-fno-rtti","-I",str(COMP/"include"),str(p/"test.cpp"),
                str(COMP/"src/gmr.cpp"),str(p/"bridge.o"),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
