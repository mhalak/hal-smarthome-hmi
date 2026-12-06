"""Shared climate query and simulator use actual GMR/configuration services."""
from pathlib import Path
import os, shlex, subprocess, tempfile, unittest
ROOT=Path(__file__).resolve().parents[2]/"firmware/components"
GMR=ROOT/"gmr"
CFG=ROOT/"platform_services/configuration"
BSP=ROOT/"bsp/storage"
CLIMATE=ROOT/"application/climate_shared"

class ClimateGmrTests(unittest.TestCase):
    def test_dynamic_inventory_and_samples(self):
        source=r"""
#include "climate_gmr.h"
#include "climate_gmr_bench.h"
#include "hmi_climate_bench.h"
#include "gmr.h"
#include <cassert>
#include <cstring>

struct Store { uint8_t bytes[4096]{};size_t n=0; };
static hmi_storage_result_t read(void *ctx,const char *,const char *,uint8_t *out,size_t cap,size_t *n)
{
    auto &s=*static_cast<Store *>(ctx);
    if(!s.n)return HMI_STORAGE_NOT_FOUND;
    *n=s.n;
    if(cap<s.n)return HMI_STORAGE_BUFFER_TOO_SMALL;
    std::memcpy(out,s.bytes,s.n);return HMI_STORAGE_OK;
}
static hmi_storage_result_t commit(void *ctx,const char *,const char *,const uint8_t *data,size_t n)
{
    auto &s=*static_cast<Store *>(ctx);
    assert(n<=sizeof s.bytes);std::memcpy(s.bytes,data,n);s.n=n;return HMI_STORAGE_OK;
}
static climate_gmr_snapshot_t view;
static climate_gmr_workspace_t work;
static gmr_result_t fail_after_read(hmi_gmr_config_t *c,gmr_t *r,uint64_t now,
                                  climate_gmr_workspace_t *w,climate_gmr_snapshot_t *out)
{
    assert(climate_gmr_read(c,r,now,w,out)==GMR_OK&&out->count);
    return GMR_CONFLICT;
}
int main()
{
    auto *r=gmr_create(64);assert(r);
    Store s;
    const hmi_storage_port_t port={&s,read,commit};
    const hmi_record_store_t storage={&port,"test","climate",sizeof s.bytes};
    hmi_gmr_config_t *c=nullptr;
    assert(climate_gmr_read(c,r,0,&work,&view)==GMR_BAD_ARGUMENT&&view.count==0);
    assert(hmi_climate_bench_boot(r,&storage,&c)==HMI_GMR_CONFIG_OK);
    assert(climate_gmr_read(c,r,0,&work,&view)==GMR_OK&&view.count==2);
    assert(view.zones[0].temperature.state==HVAC_MISSING);
    assert(!std::strcmp(view.zones[0].id,"sample_a")&&!std::strcmp(view.zones[1].floor,"Upper floor"));
    assert(climate_gmr_bench_publish(c,r,100,&work,&view)==GMR_OK);
    assert(climate_gmr_read(c,r,100,&work,&view)==GMR_OK);
    assert(view.zones[0].temperature.state==HVAC_VALID&&view.zones[0].temperature.value==21);
    assert(indoor_average(view.zones,view.count).valid==2);
    gmr_handle_t h=0;
    assert(gmr_find(r,GMR_LOCAL,"climate.zones.sample_a.humidity",&h)==GMR_OK);
    gmr_sample_t sample{};
    assert(gmr_read(r,GMR_LOCAL,h,100,&sample)==GMR_OK&&sample.quality==GMR_VALID);
    assert(climate_gmr_read(c,r,30101,&work,&view)==GMR_OK&&view.zones[0].temperature.state==HVAC_STALE);
    const uint64_t old=view.registry_revision;
    gmr_collection_meta_t meta{};std::strcpy(meta.id,"floor");meta.type=GMR_TEXT;
    std::strcpy(meta.value.text,"First");
    gmr_collection_instance_t zone={"arbitrary_zone","New room",&meta,1};
    const gmr_collection_manifest_entry_t entry={"climate.zones",1,&zone,1};
    gmr_collection_manifest_t next={2,&entry,1};
    assert(hmi_gmr_config_apply(c,&next)==HMI_GMR_CONFIG_OK);
    assert(climate_gmr_read(c,r,30102,&work,&view)==GMR_OK&&view.count==1&&view.registry_revision!=old);
    assert(!std::strcmp(view.zones[0].name,"New room")&&!std::strcmp(view.zones[0].floor,"First"));
    assert(view.zones[0].temperature.state==HVAC_MISSING);
    assert(climate_gmr_bench_publish(c,r,30103,&work,&view)==GMR_OK);
    assert(climate_gmr_read(c,r,30103,&work,&view)==GMR_OK&&view.zones[0].temperature.state==HVAC_VALID);
    assert(gmr_find(r,GMR_LOCAL,"climate.zones.sample_a.temperature",&h)==GMR_NOT_FOUND);
    assert(gmr_find(r,GMR_LOCAL,"climate.zones.arbitrary_zone.temperature",&h)==GMR_OK);
    sample={};sample.type=GMR_F32;sample.quality=GMR_VALID;sample.received_ms=30104;sample.value.f32=0;
    assert(gmr_write(r,GMR_TRANSPORT,h,&sample)==GMR_DENIED);
    assert(gmr_write(r,GMR_SIMULATOR,h,&sample)==GMR_OK);
    assert(climate_gmr_read(c,r,30104,&work,&view)==GMR_OK&&view.zones[0].temperature.value==0);
    sample.quality=GMR_INVALID;sample.received_ms++;
    assert(gmr_write(r,GMR_SIMULATOR,h,&sample)==GMR_OK);
    assert(climate_gmr_read(c,r,30105,&work,&view)==GMR_OK&&view.zones[0].temperature.state==HVAC_INVALID);
    next.revision=3;std::strcpy(zone.label,"Renamed");
    assert(hmi_gmr_config_apply(c,&next)==HMI_GMR_CONFIG_OK);
    assert(climate_gmr_read(c,r,30105,&work,&view)==GMR_OK&&!std::strcmp(view.zones[0].name,"Renamed"));
    climate_gmr_poll_state_t poll{};
    // First render, unchanged refresh, measurement changes and invalid clock.
    assert(climate_gmr_poll(&poll,c,r,true,30106,&work,&view,climate_gmr_bench_publish));
    assert(view.count==1&&view.zones[0].temperature.value==21);
    assert(!climate_gmr_poll(&poll,c,r,true,30107,&work,&view,climate_gmr_bench_publish));
    assert(climate_gmr_poll(&poll,c,r,false,0,&work,&view,climate_gmr_bench_publish));
    assert(view.count==0);
    assert(!climate_gmr_poll(&poll,c,r,false,0,&work,&view,climate_gmr_bench_publish));
    assert(climate_gmr_poll(&poll,c,r,true,30108,&work,&view,climate_gmr_bench_publish));
    assert(view.count==1);
    // A production/no-producer reader does not overwrite incoming samples.
    sample.quality=GMR_VALID;sample.value.f32=0;sample.received_ms=30109;
    assert(gmr_write(r,GMR_SIMULATOR,h,&sample)==GMR_OK);
    assert(climate_gmr_poll(&poll,c,r,true,30109,&work,&view,nullptr));
    assert(view.count==1&&view.zones[0].temperature.value==0);
    assert(!climate_gmr_poll(&poll,c,r,true,30110,&work,&view,nullptr));
    assert(climate_gmr_poll(&poll,c,r,true,60110,&work,&view,nullptr));
    assert(view.zones[0].temperature.state==HVAC_STALE);
    assert(!climate_gmr_poll(&poll,c,r,true,60111,&work,&view,nullptr));
    // Structural changes must repaint even if values remain unchanged.
    next.revision=4;std::strcpy(zone.label,"Another label");
    assert(hmi_gmr_config_apply(c,&next)==HMI_GMR_CONFIG_OK);
    assert(climate_gmr_poll(&poll,c,r,true,60112,&work,&view,nullptr));
    assert(!std::strcmp(view.zones[0].name,"Another label"));
    assert(climate_gmr_poll(&poll,nullptr,r,true,60113,&work,&view,nullptr));
    assert(view.count==0);
    assert(!climate_gmr_poll(&poll,nullptr,r,true,60114,&work,&view,nullptr));
    assert(climate_gmr_poll(&poll,c,r,true,60115,&work,&view,nullptr));
    assert(view.count==1);
    assert(climate_gmr_poll(&poll,c,r,true,60116,&work,&view,fail_after_read));
    assert(view.count==0&&view.manifest_revision==0&&view.registry_revision==0);
    assert(!climate_gmr_poll(nullptr,c,r,true,60117,&work,&view,nullptr));
    assert(!climate_gmr_poll(&poll,c,r,true,60117,&work,nullptr,nullptr));
    hmi_gmr_config_destroy(c);gmr_destroy(r);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"test.cpp";exe=p/("test.exe" if os.name=="nt" else "test")
            src.write_text(source,encoding="utf-8")
            inc=["-I",str(GMR/"include"),"-I",str(CFG),"-I",str(BSP),"-I",str(CLIMATE)]
            cc=shlex.split(os.environ.get("CC","cc"))
            cxx=shlex.split(os.environ.get("CXX","c++"))
            objs=[]
            for f in [BSP/"storage_port.c",CFG/"hmi_record_store.c",CFG/"hmi_climate_schema.c",CFG/"hmi_climate_bench.c",CLIMATE/"climate_gmr.c",CLIMATE/"climate_gmr_bench.c"]:
                obj=p/(f.stem+".o");objs.append(str(obj))
                subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic"]+inc+["-c",str(f),"-o",str(obj)],check=True)
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread","-fno-exceptions","-fno-rtti"]+inc+
                [str(src),str(CFG/"hmi_gmr_config.cpp"),str(GMR/"src/gmr.cpp"),str(GMR/"src/gmr_ledger.cpp"),
                str(GMR/"collections/dynamic_collections.cpp"),str(GMR/"collections/gmr_record.cpp")]+objs+["-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
