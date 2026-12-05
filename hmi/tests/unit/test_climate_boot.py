"""Shared climate schema and isolated bench configuration boot."""
from pathlib import Path
import os, shlex, subprocess, tempfile, unittest
ROOT=Path(__file__).resolve().parents[2]/"firmware/components"
GMR=ROOT/"gmr"
CFG=ROOT/"platform_services/configuration"
BSP=ROOT/"bsp/storage"

class ClimateBootTests(unittest.TestCase):
    def test_seed_restore_and_change_inventory(self):
        source=r"""
#include "hmi_climate_schema.h"
#include "hmi_climate_bench.h"
#include "gmr.h"
#include <cassert>
#include <cstring>

struct Store { uint8_t bytes[4096]{};size_t n=0;unsigned writes=0; };
static hmi_storage_result_t read(void *ctx,const char *,const char *,uint8_t *out,size_t cap,size_t *n)
{
    auto &s=*static_cast<Store *>(ctx);
    if(!s.n)return HMI_STORAGE_NOT_FOUND;
    *n=s.n;
    if(cap<s.n)return HMI_STORAGE_BUFFER_TOO_SMALL;
    std::memcpy(out,s.bytes,s.n);
    return HMI_STORAGE_OK;
}
static hmi_storage_result_t commit(void *ctx,const char *,const char *,const uint8_t *data,size_t n)
{
    auto &s=*static_cast<Store *>(ctx);
    assert(n<=sizeof s.bytes);std::memcpy(s.bytes,data,n);s.n=n;s.writes++;
    return HMI_STORAGE_OK;
}
static gmr_handle_t find(gmr_t *r,const char *name)
{
    gmr_handle_t h=0;assert(gmr_find(r,GMR_LOCAL,name,&h)==GMR_OK);return h;
}
int main()
{
    const auto *production=hmi_climate_schema(false),*bench=hmi_climate_schema(true);
    assert(production&&bench&&!std::strcmp(production->id,"climate.zones"));
    assert(production->field_count==4&&bench->field_count==4);
    for(size_t i=0;i<4;i++){
        assert(production->fields[i].write_mask==GMR_TRANSPORT);
        assert(bench->fields[i].write_mask==GMR_SIMULATOR);
        assert(!(production->fields[i].read_mask&GMR_SIMULATOR));
        assert(!(bench->fields[i].read_mask&GMR_TRANSPORT));
    }
    Store s;
    const hmi_storage_port_t port={&s,read,commit};
    const hmi_record_store_t store={&port,"bench","climate",sizeof s.bytes};
    auto *r=gmr_create(64);assert(r);
    hmi_gmr_config_t *c=nullptr;
    assert(hmi_climate_bench_boot(r,&store,&c)==HMI_GMR_CONFIG_OK&&c&&s.writes==1);
    const auto *m=hmi_gmr_config_manifest(c);
    assert(m&&m->revision==1&&m->entries[0].instance_count==2);
    const auto a=find(r,"climate.zones.sample_a.temperature");
    gmr_sample_t sample{};
    assert(gmr_read(r,GMR_LOCAL,a,0,&sample)==GMR_OK&&sample.quality==GMR_MISSING);
    sample.type=GMR_F32;sample.quality=GMR_VALID;sample.value.f32=22;
    assert(gmr_write(r,GMR_TRANSPORT,a,&sample)==GMR_DENIED);
    assert(gmr_write(r,GMR_SIMULATOR,a,&sample)==GMR_OK);
    // Replace inventory with a new arbitrary zone; no compiled list needed.
    gmr_collection_meta_t meta{};std::strcpy(meta.id,"floor");meta.type=GMR_TEXT;
    std::strcpy(meta.value.text,"Upper floor");
    gmr_collection_instance_t zone={"new_zone","New zone",&meta,1};
    const gmr_collection_manifest_entry_t entry={"climate.zones",1,&zone,1};
    const gmr_collection_manifest_t next={2,&entry,1};
    assert(hmi_gmr_config_apply(c,&next)==HMI_GMR_CONFIG_OK&&s.writes==2);
    const auto added=find(r,"climate.zones.new_zone.temperature");
    assert(added!=a);
    hmi_gmr_config_destroy(c);gmr_destroy(r);c=nullptr;
    r=gmr_create(64);assert(r);
    assert(hmi_climate_bench_boot(r,&store,&c)==HMI_GMR_CONFIG_OK&&s.writes==2);
    assert(hmi_gmr_config_revision(c)==2&&find(r,"climate.zones.new_zone.temperature")==added);
    assert(gmr_read(r,GMR_LOCAL,added,0,&sample)==GMR_OK&&sample.quality==GMR_MISSING);
    gmr_handle_t h=0;
    assert(gmr_find(r,GMR_LOCAL,"climate.zones.sample_a.temperature",&h)==GMR_NOT_FOUND);
    hmi_gmr_config_destroy(c);gmr_destroy(r);c=nullptr;
    s.bytes[0]^=1;r=gmr_create(64);assert(r);
    assert(hmi_climate_bench_boot(r,&store,&c)==HMI_GMR_CONFIG_RECOVERY_REQUIRED&&!c&&s.writes==2);
    gmr_destroy(r);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"test.cpp";exe=p/("test.exe" if os.name=="nt" else "test")
            src.write_text(source,encoding="utf-8")
            inc=["-I",str(GMR/"include"),"-I",str(CFG),"-I",str(BSP)]
            cc=shlex.split(os.environ.get("CC","cc"))
            cxx=shlex.split(os.environ.get("CXX","c++"))
            objs=[]
            for f in [BSP/"storage_port.c",CFG/"hmi_record_store.c",CFG/"hmi_climate_schema.c",CFG/"hmi_climate_bench.c"]:
                obj=p/(f.stem+".o");objs.append(str(obj))
                subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic"]+inc+["-c",str(f),"-o",str(obj)],check=True)
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread","-fno-exceptions","-fno-rtti"]+inc+
                [str(src),str(CFG/"hmi_gmr_config.cpp"),str(GMR/"src/gmr.cpp"),str(GMR/"src/gmr_ledger.cpp"),
                str(GMR/"collections/dynamic_collections.cpp"),str(GMR/"collections/gmr_record.cpp")]+objs+["-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
