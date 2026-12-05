"""End-to-end configuration activation with real GMR and fake durable storage."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]/"firmware/components"
GMR=ROOT/"gmr"
CFG=ROOT/"platform_services/configuration"
BSP=ROOT/"bsp/storage"

class ConfigActivationTests(unittest.TestCase):
    def test_activation_and_reboot(self):
        source=r"""
#include "hmi_gmr_config.h"
#include "gmr.h"
#include <cassert>
#include <cstring>

struct Fake {
    uint8_t bytes[4096]{};
    size_t size=0;
    unsigned writes=0;
    enum Mode { NEW, OLD, UNKNOWN_NEW, CORRUPT, UNREADABLE } mode=NEW;
    bool unavailable=false;
    gmr_t *registry=nullptr;
};
static hmi_storage_result_t read_record(void *ctx,const char *,const char *,
                                       uint8_t *out,size_t cap,size_t *written)
{
    auto &f=*static_cast<Fake *>(ctx);
    if(f.unavailable)return HMI_STORAGE_UNAVAILABLE;
    if(!f.size)return HMI_STORAGE_NOT_FOUND;
    *written=f.size;
    if(cap<f.size)return HMI_STORAGE_BUFFER_TOO_SMALL;
    std::memcpy(out,f.bytes,f.size);
    return HMI_STORAGE_OK;
}
static hmi_storage_result_t write_record(void *ctx,const char *,const char *,
                                        const uint8_t *bytes,size_t size)
{
    auto &f=*static_cast<Fake *>(ctx);f.writes++;
    // Simulate a producer while storage I/O is in progress.
    if(f.registry){
        gmr_handle_t h=0;
        if(gmr_find(f.registry,GMR_LOCAL,"climate.zones.a.temperature",&h)==GMR_OK){
            gmr_sample_t s{};s.type=GMR_F32;s.quality=GMR_VALID;s.received_ms=f.writes;s.value.f32=25;
            assert(gmr_write(f.registry,GMR_TRANSPORT,h,&s)==GMR_OK);
        }
        gmr_descriptor_t forbidden{};std::strcpy(forbidden.name,"static.during_io");
        std::strcpy(forbidden.owner,"system");std::strcpy(forbidden.group,"system");
        forbidden.type=GMR_BOOL;forbidden.read_mask=GMR_LOCAL;forbidden.handle=2;
        assert(gmr_register(f.registry,&forbidden,&h)==GMR_CONFLICT);
    }
    if(f.mode==Fake::OLD)return HMI_STORAGE_COMMIT_UNKNOWN;
    if(f.mode==Fake::CORRUPT){f.bytes[0]=0xff;f.size=1;return HMI_STORAGE_COMMIT_UNKNOWN;}
    assert(size<=sizeof f.bytes);
    std::memcpy(f.bytes,bytes,size);f.size=size;
    if(f.mode==Fake::UNREADABLE)f.unavailable=true;
    return f.mode==Fake::NEW?HMI_STORAGE_OK:HMI_STORAGE_COMMIT_UNKNOWN;
}
static gmr_handle_t find(gmr_t *r,const char *name)
{
    gmr_handle_t h=0;assert(gmr_find(r,GMR_LOCAL,name,&h)==GMR_OK);return h;
}
int main()
{
    gmr_collection_field_t field{};
    std::strcpy(field.id,"temperature");std::strcpy(field.unit,"C");
    field.type=GMR_F32;field.read_mask=GMR_LOCAL|GMR_TRANSPORT;field.write_mask=GMR_TRANSPORT;
    gmr_collection_schema_t schema={"climate.zones",1,&field,1,nullptr,0};
    gmr_collection_instance_t zones[]={{"a","Kitchen",nullptr,0},{"b","Bedroom",nullptr,0}};
    gmr_collection_manifest_entry_t entry={"climate.zones",1,zones,2};
    gmr_collection_manifest_t manifest={1,&entry,1};
    Fake f;
    const hmi_storage_port_t port={&f,read_record,write_record};
    const hmi_record_store_t store={&port,"gmr","manifest",sizeof f.bytes};
    const gmr_ledger_config_t range={4,5,1000,33};
    const gmr_reserved_range_t reserved[]={{1,3,0,100}};
    auto *r=gmr_create(8);assert(r);f.registry=r;
    auto *c=hmi_gmr_config_create(r,&schema,1,&range,reserved,1,&store);
    assert(c);
    assert(hmi_gmr_config_apply(c,&manifest)==HMI_GMR_CONFIG_NOT_READY);
    assert(hmi_gmr_config_boot(c)==HMI_GMR_CONFIG_OK);
    assert(hmi_gmr_config_revision(c)==0);
    assert(hmi_gmr_config_apply(c,&manifest)==HMI_GMR_CONFIG_OK&&f.writes==1);
    const auto a=find(r,"climate.zones.a.temperature"),b=find(r,"climate.zones.b.temperature");
    assert(a==4&&b==5);
    assert(hmi_gmr_config_revision(c)==1);
    assert(hmi_gmr_config_manifest(c)&&hmi_gmr_config_manifest(c)->entries[0].instance_count==2);
    assert(hmi_gmr_config_apply(c,&manifest)==HMI_GMR_CONFIG_UNCHANGED&&f.writes==1);
    // Canonical record equality is independent of instance order.
    auto swap=zones[0];zones[0]=zones[1];zones[1]=swap;
    assert(hmi_gmr_config_apply(c,&manifest)==HMI_GMR_CONFIG_UNCHANGED&&f.writes==1);
    swap=zones[0];zones[0]=zones[1];zones[1]=swap;
    std::strcpy(zones[0].label,"Renamed");
    assert(hmi_gmr_config_apply(c,&manifest)==HMI_GMR_CONFIG_REJECTED&&f.writes==1);
    manifest.revision=2;entry.instance_count=1;
    f.mode=Fake::OLD;
    assert(hmi_gmr_config_apply(c,&manifest)==HMI_GMR_CONFIG_STORAGE_OLD);
    assert(hmi_gmr_config_revision(c)==1&&find(r,"climate.zones.b.temperature")==b);
    f.mode=Fake::UNKNOWN_NEW;
    assert(hmi_gmr_config_apply(c,&manifest)==HMI_GMR_CONFIG_OK&&hmi_gmr_config_revision(c)==2);
    gmr_sample_t sample{};
    assert(gmr_read(r,GMR_LOCAL,a,10,&sample)==GMR_OK&&sample.value.f32==25);
    assert(gmr_read(r,GMR_LOCAL,b,10,&sample)==GMR_NOT_FOUND);
    hmi_gmr_config_destroy(c);gmr_destroy(r);
    // A static alias registered before boot must not conceal an inactive
    // durable identity. Reject the entire restore, not just the conflicting row.
    r=gmr_create(8);assert(r);f.registry=r;
    gmr_descriptor_t collision{};collision.handle=1;collision.type=GMR_F32;
    collision.read_mask=GMR_LOCAL;std::strcpy(collision.name,"climate.zones.b.temperature");
    std::strcpy(collision.owner,"test");std::strcpy(collision.group,"test");
    gmr_handle_t existing=0;assert(gmr_register(r,&collision,&existing)==GMR_OK);
    c=hmi_gmr_config_create(r,&schema,1,&range,reserved,1,&store);assert(c);
    assert(hmi_gmr_config_boot(c)==HMI_GMR_CONFIG_RECOVERY_REQUIRED);
    assert(gmr_find(r,GMR_LOCAL,"climate.zones.a.temperature",&existing)==GMR_NOT_FOUND);
    hmi_gmr_config_destroy(c);gmr_destroy(r);
    // Cold boot: stable addresses, inactive identity is still protected, no live telemetry restored.
    r=gmr_create(8);assert(r);f.registry=r;
    c=hmi_gmr_config_create(r,&schema,1,&range,reserved,1,&store);assert(c);
    assert(hmi_gmr_config_boot(c)==HMI_GMR_CONFIG_OK&&hmi_gmr_config_revision(c)==2);
    assert(find(r,"climate.zones.a.temperature")==a);
    assert(gmr_read(r,GMR_LOCAL,a,10,&sample)==GMR_OK&&sample.quality==GMR_MISSING);
    gmr_descriptor_t alias{};alias.handle=1;alias.type=GMR_F32;alias.read_mask=GMR_LOCAL;
    std::strcpy(alias.name,"climate.zones.b.temperature");std::strcpy(alias.owner,"x");std::strcpy(alias.group,"x");
    gmr_handle_t h=0;assert(gmr_register(r,&alias,&h)==GMR_CONFLICT);
    manifest.revision=3;entry.instance_count=2;std::strcpy(zones[1].id,"c");
    f.mode=Fake::UNREADABLE;
    assert(hmi_gmr_config_apply(c,&manifest)==HMI_GMR_CONFIG_RECOVERY_REQUIRED);
    assert(hmi_gmr_config_revision(c)==2);
    assert(gmr_find(r,GMR_LOCAL,"climate.zones.c.temperature",&h)==GMR_NOT_FOUND);
    const unsigned writes=f.writes;
    assert(hmi_gmr_config_apply(c,&manifest)==HMI_GMR_CONFIG_RECOVERY_REQUIRED&&f.writes==writes);
    hmi_gmr_config_destroy(c);gmr_destroy(r);
    f.unavailable=false;r=gmr_create(8);f.registry=r;
    c=hmi_gmr_config_create(r,&schema,1,&range,reserved,1,&store);assert(c);
    assert(hmi_gmr_config_boot(c)==HMI_GMR_CONFIG_OK&&hmi_gmr_config_revision(c)==3);
    assert(find(r,"climate.zones.c.temperature")==6);
    manifest.revision=4;std::strcpy(zones[1].id,"b");f.mode=Fake::NEW;
    assert(hmi_gmr_config_apply(c,&manifest)==HMI_GMR_CONFIG_OK);
    assert(find(r,"climate.zones.b.temperature")==b);
    assert(gmr_read(r,GMR_LOCAL,b,10,&sample)==GMR_OK&&sample.quality==GMR_MISSING);
    hmi_gmr_config_destroy(c);gmr_destroy(r);
    // Corruption is not factory reset.
    f.bytes[0]^=1;r=gmr_create(8);f.registry=r;
    c=hmi_gmr_config_create(r,&schema,1,&range,reserved,1,&store);assert(c);
    assert(hmi_gmr_config_boot(c)==HMI_GMR_CONFIG_RECOVERY_REQUIRED);
    assert(hmi_gmr_config_apply(c,&manifest)==HMI_GMR_CONFIG_RECOVERY_REQUIRED);
    hmi_gmr_config_destroy(c);gmr_destroy(r);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"activation.cpp";exe=p/("activation.exe" if os.name=="nt" else "activation")
            src.write_text(source,encoding="utf-8")
            inc=["-I",str(GMR/"include"),"-I",str(CFG),"-I",str(BSP)]
            cc=shlex.split(os.environ.get("CC","cc"))
            cxx=shlex.split(os.environ.get("CXX","c++"))
            objs=[]
            for f in [BSP/"storage_port.c",CFG/"hmi_record_store.c"]:
                obj=p/(f.stem+".o");objs.append(str(obj))
                subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic"]+inc+["-c",str(f),"-o",str(obj)],check=True)
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread","-fno-exceptions","-fno-rtti"]+inc+
                [str(src),str(CFG/"hmi_gmr_config.cpp"),str(GMR/"src/gmr.cpp"),str(GMR/"src/gmr_ledger.cpp"),
                str(GMR/"collections/dynamic_collections.cpp"),str(GMR/"collections/gmr_record.cpp")]+objs+["-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
