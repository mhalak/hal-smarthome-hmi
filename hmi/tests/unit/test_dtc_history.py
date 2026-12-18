"""Late DTC history with a fake store, no ESP-IDF or GUI."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

DIAG = Path(__file__).resolve().parents[2] / "firmware/components/platform_services/diagnostics"


class HistoryTests(unittest.TestCase):
    def test_persistence(self):
        source = r"""
#include "diagnostic_history.h"
#include <assert.h>
#include <string.h>
static uint8_t bytes[1024];
static size_t length;
static unsigned writes;
static bool fail;
static bool save(const uint8_t *p,size_t n){
    writes++;
    assert(n<=sizeof bytes);
    if(fail)return false;
    memcpy(bytes,p,n);length=n;
    return true;
}
static hmi_dcore_t core;
static hmi_dcore_dtc_t rows[HMI_DCORE_DTCS];
static void boot(void){
    hmi_dcore_config_t cfg={.reset=HMI_DCORE_RESET_POWER_ON};
    assert(hmi_dcore_init(&core,&cfg)==HMI_DCORE_OK);
}
int main(void){
    boot();
    assert(hmi_dtc_history_restore(NULL,0));
    hmi_dtc_history_tick(&core,0,save);
    assert(!writes);
    assert(hmi_dcore_checkpoint(&core,0x010001)==HMI_DCORE_OK);
    hmi_dtc_history_tick(&core,1,save);
    assert(!writes);
    assert(hmi_dcore_report_dtc(&core,0x058001,NULL,0)==HMI_DCORE_OK);
    hmi_dtc_history_tick(&core,2,save);
    assert(writes==1 && length>0);
    hmi_dtc_history_tick(&core,62,save);
    assert(writes==1);
    boot();
    assert(hmi_dtc_history_restore(bytes,length));
    assert(hmi_dtc_history_rows(&core,rows)==1 && !rows[0].active && rows[0].count==1);
    assert(hmi_dcore_report_dtc(&core,0x058001,NULL,0)==HMI_DCORE_OK);
    assert(hmi_dtc_history_rows(&core,rows)==1 && rows[0].active && rows[0].count==2);
    fail=true;
    hmi_dtc_history_tick(&core,4,save);
    assert(writes==2 && !hmi_dtc_history_available());
    hmi_dtc_history_tick(&core,63,save);
    assert(writes==2);
    fail=false;
    hmi_dtc_history_tick(&core,64,save);
    assert(writes==3 && hmi_dtc_history_available());
    assert(hmi_dcore_clear_dtc(&core,0x058001)==HMI_DCORE_OK);
    hmi_dtc_history_tick(&core,125,save);
    assert(writes==3);
    boot();
    assert(hmi_dtc_history_restore(bytes,length));
    assert(hmi_dtc_history_rows(&core,rows)==1 && rows[0].count==2 && !rows[0].active);
    for(unsigned i=0;i<HMI_DCORE_DTCS;i++)
        assert(hmi_dcore_report_dtc(&core,0x018001+i,NULL,0)==HMI_DCORE_OK);
    assert(hmi_dtc_history_rows(&core,rows)==HMI_DCORE_DTCS);
    for(unsigned i=0;i<HMI_DCORE_DTCS;i++)assert(rows[i].active);
    boot();
    assert(!hmi_dtc_history_restore(bytes,length-1));
    bytes[10]^=1;
    assert(!hmi_dtc_history_restore(bytes,length));
    assert(!hmi_dtc_history_available() && !hmi_dtc_history_rows(&core,rows));
    assert(hmi_dcore_report_dtc(&core,0x058002,NULL,0)==HMI_DCORE_OK);
    assert(hmi_dtc_history_rows(&core,rows)==1 && rows[0].active);
    hmi_dtc_history_tick(&core,200,save);
    assert(writes==3);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            src, exe = Path(tmp)/"test.c", Path(tmp)/"test"
            src.write_text(source)
            subprocess.run(shlex.split(os.environ.get("CC","cc")) + [
                "-std=c11","-Wall","-Wextra","-Werror","-I",str(DIAG/"include"),
                str(src),str(DIAG/"diagnostic_core.c"),str(DIAG/"diagnostic_history.c"),
                "-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
