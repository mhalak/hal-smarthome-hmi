"""Copied manifest queries remain coherent during configuration storage."""
from pathlib import Path
import os, shlex, subprocess, tempfile, unittest
ROOT=Path(__file__).resolve().parents[2]/"firmware/components"
GMR=ROOT/"gmr"
CFG=ROOT/"platform_services/configuration"
BSP=ROOT/"bsp/storage"

class CollectionQueryTests(unittest.TestCase):
    def test_collection_pages(self):
        source=r"""
#include "hmi_gmr_config.h"
#include "gmr.h"
#include <cassert>
#include <cstring>

struct Store {
    uint8_t bytes[4096]{};size_t n=0;
    hmi_gmr_config_t *manager=nullptr;
    unsigned during=0;
    bool retain=false;
};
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
    hmi_collection_page_t page{};
    hmi_collection_row_t row{};
    // Query while a structural reservation is held during storage.
    // The previous published manifest remains readable.
    assert(hmi_gmr_config_query(s.manager,"climate.zones",0,nullptr,&row,1,&page)==GMR_OK);
    assert(page.manifest_revision==s.during);
    if(s.during)assert(!std::strcmp(row.label,"Kitchen"));
    if(s.retain)return HMI_STORAGE_COMMIT_UNKNOWN;
    assert(n<=sizeof s.bytes);std::memcpy(s.bytes,data,n);s.n=n;
    return HMI_STORAGE_OK;
}
int main()
{
    gmr_collection_field_t field{};
    std::strcpy(field.id,"temperature");std::strcpy(field.unit,"C");
    field.type=GMR_F32;field.read_mask=GMR_LOCAL;field.write_mask=GMR_TRANSPORT;
    const gmr_collection_meta_def_t md[]={{"floor",GMR_TEXT,true}};
    const gmr_collection_schema_t schema={"climate.zones",1,&field,1,md,1};
    gmr_collection_meta_t meta{};std::strcpy(meta.id,"floor");meta.type=GMR_TEXT;
    std::strcpy(meta.value.text,"Ground");
    gmr_collection_instance_t zones[]={{"b","Bedroom",&meta,1},{"a","Kitchen",&meta,1}};
    gmr_collection_manifest_entry_t entry={"climate.zones",1,zones,2};
    gmr_collection_manifest_t manifest={1,&entry,1};
    const gmr_ledger_config_t range={4,8,1000,33};
    Store store;
    const hmi_storage_port_t port={&store,read,commit};
    const hmi_record_store_t storage={&port,"test","manifest",sizeof store.bytes};
    auto *r=gmr_create(16);assert(r);
    auto *c=hmi_gmr_config_create(r,&schema,1,&range,nullptr,0,&storage);assert(c);store.manager=c;
    hmi_collection_page_t page{};
    hmi_collection_row_t row{};
    assert(hmi_gmr_config_query(c,"climate.zones",0,nullptr,&row,1,&page)==GMR_CONFLICT);
    assert(hmi_gmr_config_boot(c)==HMI_GMR_CONFIG_OK);
    assert(hmi_gmr_config_query(c,"climate.zones",0,nullptr,&row,1,&page)==GMR_OK&&page.total==0&&page.manifest_revision==0);
    assert(hmi_gmr_config_apply(c,&manifest)==HMI_GMR_CONFIG_OK);
    assert(hmi_gmr_config_query(c,"climate.zones",0,nullptr,&row,1,&page)==GMR_OK);
    assert(page.total==2&&page.written==1&&page.next_offset==1&&page.has_more&&page.manifest_revision==1);
    assert(!std::strcmp(row.id,"a")&&!std::strcmp(row.label,"Kitchen"));
    assert(row.metadata_count==1&&!std::strcmp(row.metadata[0].value.text,"Ground"));
    const hmi_collection_page_t old=page;
    const hmi_collection_row_t copy=row;
    assert(hmi_gmr_config_query(c,"climate.zones",1,&old,&row,1,&page)==GMR_OK);
    assert(!std::strcmp(row.id,"b")&&!page.has_more&&page.next_offset==2);
    assert(hmi_gmr_config_query(c,"climate.zones",1,nullptr,&row,1,&page)==GMR_BAD_ARGUMENT);
    assert(hmi_gmr_config_query(c,"unknown",0,nullptr,&row,1,&page)==GMR_NOT_FOUND);
    assert(hmi_gmr_config_query(c,"climate.zones",0,nullptr,&row,0,&page)==GMR_BAD_ARGUMENT);
    store.during=1;manifest.revision=2;std::strcpy(zones[1].label,"Renamed");
    std::strcpy(meta.value.text,"Upper");
    store.retain=true;
    assert(hmi_gmr_config_apply(c,&manifest)==HMI_GMR_CONFIG_STORAGE_OLD);
    assert(hmi_gmr_config_query(c,"climate.zones",0,&old,&row,1,&page)==GMR_OK);
    assert(!std::strcmp(row.label,"Kitchen"));
    store.retain=false;
    assert(hmi_gmr_config_apply(c,&manifest)==HMI_GMR_CONFIG_OK);
    row=copy;page=old;
    assert(hmi_gmr_config_query(c,"climate.zones",1,&old,&row,1,&page)==GMR_CONFLICT);
    assert(!std::strcmp(row.label,"Kitchen")&&page.manifest_revision==1);
    assert(hmi_gmr_config_query(c,"climate.zones",0,nullptr,&row,1,&page)==GMR_OK);
    assert(page.manifest_revision==2&&page.registry_revision!=old.registry_revision);
    assert(!std::strcmp(row.label,"Renamed")&&!std::strcmp(row.metadata[0].value.text,"Upper"));
    assert(!std::strcmp(copy.metadata[0].value.text,"Ground"));
    gmr_handle_t h=0;
    assert(gmr_find(r,GMR_LOCAL,"climate.zones.a.temperature",&h)==GMR_OK);
    gmr_sample_t sample{};
    assert(gmr_read_batch_fenced(r,GMR_LOCAL,&h,1,0,page.registry_revision,&sample,nullptr)==GMR_OK);
    assert(gmr_read_batch_fenced(r,GMR_LOCAL,&h,1,0,old.registry_revision,&sample,nullptr)==GMR_CONFLICT);
    hmi_gmr_config_destroy(c);gmr_destroy(r);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"test.cpp";exe=p/("test.exe" if os.name=="nt" else "test")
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
            subprocess.run([str(exe)],check=True,timeout=10)
