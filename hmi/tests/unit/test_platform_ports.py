"""Portable storage and clock ports with injected fake backends."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

BSP = Path(__file__).resolve().parents[2] / "firmware/components/bsp"

class PlatformPortTests(unittest.TestCase):
    def test_storage_and_time(self):
        source=r"""
#include "hmi_storage_port.h"
#include "hmi_time_port.h"
#include <assert.h>
#include <string.h>

typedef struct {
    unsigned reads,writes,utc_reads;
    hmi_storage_result_t read_result,write_result;
    uint8_t bytes[8];size_t size;
    bool clock_ok,utc_ok;
    uint64_t monotonic;
    int64_t utc;
} fake_t;
static hmi_storage_result_t read_record(void *context,const char *ns,const char *key,
                                        uint8_t *out,size_t cap,size_t *written)
{
    fake_t *f=context;f->reads++;
    assert(strcmp(ns,"gmr")==0&&strcmp(key,"manifest")==0);
    if(f->read_result!=HMI_STORAGE_OK)return f->read_result;
    *written=f->size;
    if(cap<f->size)return HMI_STORAGE_BUFFER_TOO_SMALL;
    memcpy(out,f->bytes,f->size);
    return HMI_STORAGE_OK;
}
static hmi_storage_result_t commit_record(void *context,const char *ns,const char *key,
                                          const uint8_t *data,size_t size)
{
    fake_t *f=context;f->writes++;
    assert(strcmp(ns,"gmr")==0&&strcmp(key,"manifest")==0);
    if(f->write_result!=HMI_STORAGE_OK)return f->write_result;
    assert(size<=sizeof f->bytes);
    memcpy(f->bytes,data,size);f->size=size;
    return HMI_STORAGE_OK;
}
static bool monotonic_ms(void *context,uint64_t *out)
{
    fake_t *f=context;
    if(!f->clock_ok)return false;
    *out=f->monotonic;
    return true;
}
static bool utc_ms(void *context,int64_t *out)
{
    fake_t *f=context;f->utc_reads++;
    if(!f->utc_ok)return false;
    *out=f->utc;
    return true;
}
int main(void)
{
    fake_t f={0};
    const hmi_storage_port_t s={&f,read_record,commit_record};
    uint8_t data[]={1,2,3},out[8]={0};size_t n=99;
    assert(hmi_storage_commit(&s,"gmr","manifest",data,sizeof data)==HMI_STORAGE_OK);
    assert(f.writes==1);
    assert(hmi_storage_read(&s,"gmr","manifest",NULL,0,&n)==HMI_STORAGE_BUFFER_TOO_SMALL&&n==3);
    assert(hmi_storage_read(&s,"gmr","manifest",out,2,&n)==HMI_STORAGE_BUFFER_TOO_SMALL&&n==3&&out[0]==0);
    assert(hmi_storage_read(&s,"gmr","manifest",out,sizeof out,&n)==HMI_STORAGE_OK&&n==3&&!memcmp(data,out,3));
    f.read_result=HMI_STORAGE_NOT_FOUND;n=99;
    assert(hmi_storage_read(&s,"gmr","manifest",out,sizeof out,&n)==HMI_STORAGE_NOT_FOUND&&n==99);
    f.read_result=HMI_STORAGE_BAD_RECORD;
    assert(hmi_storage_read(&s,"gmr","manifest",out,sizeof out,&n)==HMI_STORAGE_BAD_RECORD&&n==99);
    f.read_result=HMI_STORAGE_UNAVAILABLE;
    assert(hmi_storage_read(&s,"gmr","manifest",out,sizeof out,&n)==HMI_STORAGE_UNAVAILABLE&&n==99);
    unsigned reads=f.reads;
    assert(hmi_storage_read(&s,"gmr","bad/key",out,sizeof out,&n)==HMI_STORAGE_BAD_ARGUMENT&&f.reads==reads);
    assert(hmi_storage_read(&s,"","manifest",out,sizeof out,&n)==HMI_STORAGE_BAD_ARGUMENT);
    assert(hmi_storage_read(&s,"gmr","manifest",NULL,1,&n)==HMI_STORAGE_BAD_ARGUMENT);
    assert(hmi_storage_read(&s,"gmr","manifest",out,HMI_STORAGE_MAX_RECORD_BYTES+1,&n)==HMI_STORAGE_BAD_ARGUMENT);
    f.write_result=HMI_STORAGE_COMMIT_UNKNOWN;
    assert(hmi_storage_commit(&s,"gmr","manifest",data,3)==HMI_STORAGE_COMMIT_UNKNOWN);
    unsigned writes=f.writes;
    assert(hmi_storage_commit(&s,"gmr","manifest",data,0)==HMI_STORAGE_BAD_ARGUMENT);
    assert(hmi_storage_commit(&s,"gmr","1234567890123456",data,3)==HMI_STORAGE_BAD_ARGUMENT&&f.writes==writes);
    assert(hmi_storage_commit(NULL,"gmr","manifest",data,3)==HMI_STORAGE_BAD_ARGUMENT);
    f.read_result=HMI_STORAGE_OK;f.size=0;
    assert(hmi_storage_read(&s,"gmr","manifest",out,sizeof out,&n)==HMI_STORAGE_BAD_RECORD);
    f.size=HMI_STORAGE_MAX_RECORD_BYTES+1;
    assert(hmi_storage_read(&s,"gmr","manifest",NULL,0,&n)==HMI_STORAGE_BAD_RECORD);

    const hmi_time_port_t t={&f,monotonic_ms,utc_ms};
    hmi_time_sample_t sample={55,true,123};
    assert(!hmi_time_read(&t,false,&sample)&&sample.monotonic_ms==55&&sample.utc_ms==123);
    f.clock_ok=true;f.monotonic=UINT64_C(4294967296)+42;
    f.utc_ok=true;f.utc=INT64_C(1800000000000);
    assert(hmi_time_read(&t,false,&sample)&&sample.monotonic_ms==f.monotonic&&!sample.utc_known&&sample.utc_ms==0&&f.utc_reads==0);
    assert(hmi_time_read(&t,true,&sample)&&sample.utc_known&&sample.utc_ms==f.utc&&f.utc_reads==1);
    f.utc_ok=false;
    assert(hmi_time_read(&t,true,&sample)&&!sample.utc_known&&sample.utc_ms==0);
    f.utc_ok=true;f.utc=-1;
    assert(hmi_time_read(&t,true,&sample)&&!sample.utc_known);
    assert(!hmi_time_read(NULL,true,&sample));
    const hmi_time_port_t mono_only={&f,monotonic_ms,NULL};
    assert(hmi_time_read(&mono_only,true,&sample)&&!sample.utc_known);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"test.c";exe=p/("test.exe" if os.name=="nt" else "test")
            src.write_text(source,encoding="utf-8")
            cc=shlex.split(os.environ.get("CC","cc"))
            subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic",
                "-I",str(BSP/"storage"),"-I",str(BSP/"time"),str(src),
                str(BSP/"storage/storage_port.c"),str(BSP/"time/time_port.c"),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
