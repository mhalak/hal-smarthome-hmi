"""Durable record storage reconciliation with injected failures."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]/"firmware/components"
BSP=ROOT/"bsp/storage"
CFG=ROOT/"platform_services/configuration"

class RecordStoreTests(unittest.TestCase):
    def test_reconciliation(self):
        source=r"""
#include "hmi_record_store.h"
#include <assert.h>
#include <string.h>

typedef enum { KEEP_OLD, WRITE_NEW, WRITE_OTHER, LOSE_READ, REMOVE } mode_t;
typedef struct {
    uint8_t bytes[16];
    size_t size;
    unsigned reads,writes;
    bool unavailable;
    mode_t mode;
    hmi_storage_result_t write_status;
} fake_t;
static hmi_storage_result_t read_record(void *ctx,const char *ns,const char *key,
                                        uint8_t *out,size_t cap,size_t *written)
{
    fake_t *f=ctx;
    assert(!strcmp(ns,"gmr")&&!strcmp(key,"manifest"));
    f->reads++;
    if(f->unavailable)return HMI_STORAGE_UNAVAILABLE;
    if(!f->size)return HMI_STORAGE_NOT_FOUND;
    *written=f->size;
    if(cap<f->size)return HMI_STORAGE_BUFFER_TOO_SMALL;
    memcpy(out,f->bytes,f->size);
    return HMI_STORAGE_OK;
}
static hmi_storage_result_t commit_record(void *ctx,const char *ns,const char *key,
                                          const uint8_t *data,size_t size)
{
    fake_t *f=ctx;
    assert(!strcmp(ns,"gmr")&&!strcmp(key,"manifest"));
    f->writes++;
    switch(f->mode){
    case KEEP_OLD:break;
    case WRITE_NEW:memcpy(f->bytes,data,size);f->size=size;break;
    case WRITE_OTHER:f->bytes[0]=99;f->size=1;break;
    case LOSE_READ:f->unavailable=true;break;
    case REMOVE:f->size=0;break;
    }
    return f->write_status;
}
static const uint8_t old[]={1,2,3},newer[]={4,5,6,7};
static fake_t initial(void)
{
    fake_t f={0};memcpy(f.bytes,old,sizeof old);f.size=sizeof old;
    f.write_status=HMI_STORAGE_COMMIT_UNKNOWN;return f;
}
int main(void)
{
    fake_t f=initial();
    hmi_storage_port_t port={&f,read_record,commit_record};
    uint8_t scratch[16];
    hmi_record_store_t store={&port,"gmr","manifest",sizeof scratch};
    const hmi_record_view_t before={old,sizeof old},after={newer,sizeof newer},absent={NULL,0};
    hmi_record_store_report_t report={0};
    assert(hmi_record_store_reconcile(&store,before,after,scratch,sizeof scratch,&report)==HMI_RECORD_OLD);
    assert(f.reads==2&&f.writes==1&&report.commit_attempted&&report.commit_result==HMI_STORAGE_COMMIT_UNKNOWN);
    f=initial();f.mode=WRITE_NEW;
    assert(hmi_record_store_reconcile(&store,before,after,scratch,sizeof scratch,&report)==HMI_RECORD_NEW);
    assert(f.writes==1&&report.commit_result==HMI_STORAGE_COMMIT_UNKNOWN);
    // Verified new record is idempotent and must not be written again.
    assert(hmi_record_store_reconcile(&store,before,after,scratch,sizeof scratch,&report)==HMI_RECORD_NEW);
    assert(f.writes==1&&!report.commit_attempted);
    f=initial();f.mode=WRITE_OTHER;
    assert(hmi_record_store_reconcile(&store,before,after,scratch,sizeof scratch,&report)==HMI_RECORD_RECOVERY_REQUIRED);
    assert(f.writes==1);
    // Existing unknown durable contents must not be overwritten.
    assert(hmi_record_store_reconcile(&store,before,after,scratch,sizeof scratch,&report)==HMI_RECORD_RECOVERY_REQUIRED);
    assert(f.writes==1&&!report.commit_attempted);
    f=initial();f.unavailable=true;
    assert(hmi_record_store_reconcile(&store,before,after,scratch,sizeof scratch,&report)==HMI_RECORD_RECOVERY_REQUIRED&&f.writes==0);
    f=initial();f.mode=LOSE_READ;f.write_status=HMI_STORAGE_OK;
    assert(hmi_record_store_reconcile(&store,before,after,scratch,sizeof scratch,&report)==HMI_RECORD_RECOVERY_REQUIRED&&f.writes==1);
    f=initial();f.mode=KEEP_OLD;f.write_status=HMI_STORAGE_OK;
    assert(hmi_record_store_reconcile(&store,before,after,scratch,sizeof scratch,&report)==HMI_RECORD_OLD);
    f=initial();f.mode=REMOVE;
    assert(hmi_record_store_reconcile(&store,before,after,scratch,sizeof scratch,&report)==HMI_RECORD_RECOVERY_REQUIRED);
    f=initial();f.size=0;f.mode=KEEP_OLD;
    assert(hmi_record_store_reconcile(&store,absent,after,scratch,sizeof scratch,&report)==HMI_RECORD_OLD);
    f.mode=WRITE_NEW;f.write_status=HMI_STORAGE_OK;
    assert(hmi_record_store_reconcile(&store,absent,after,scratch,sizeof scratch,&report)==HMI_RECORD_NEW);
    f=initial();
    assert(hmi_record_store_reconcile(&store,before,before,scratch,sizeof scratch,&report)==HMI_RECORD_NEW&&f.writes==0);
    assert(hmi_record_store_reconcile(&store,before,after,scratch,2,&report)==HMI_RECORD_BAD_ARGUMENT&&f.writes==0);
    assert(hmi_record_store_reconcile(&store,before,absent,scratch,sizeof scratch,&report)==HMI_RECORD_BAD_ARGUMENT);
    f.size=sizeof f.bytes;store.max_bytes=8;
    assert(hmi_record_store_reconcile(&store,before,after,scratch,sizeof scratch,&report)==HMI_RECORD_RECOVERY_REQUIRED&&f.writes==0);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"test.c";exe=p/("test.exe" if os.name=="nt" else "test")
            src.write_text(source,encoding="utf-8")
            cc=shlex.split(os.environ.get("CC","cc"))
            subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic",
                "-I",str(BSP),"-I",str(CFG),str(src),str(BSP/"storage_port.c"),
                str(CFG/"hmi_record_store.c"),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
