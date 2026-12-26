"""Water access through Cabinet uses the same protected controller."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest


class CabinetWater(unittest.TestCase):
    def test_manual_guard(self):
        components = Path(__file__).parents[2]/"firmware/components"
        with tempfile.TemporaryDirectory() as td:
            out=Path(td)/"test.exe"
            src=Path(td)/"trial.c"
            src.write_text(r"""
#include <assert.h>
#include <string.h>
#include "gmr_water.h"
#include "product_ui.h"
#define CONFIG_HMI_PANEL_DEV_REQUEST_ONLY 1
static uint64_t now=5000;
static int sends;
static gmr_water_t w;
static product_valve_state_t status;
static bool monotonic_ms(uint64_t *n){*n=now;return true;}
static bool hmi_time_utc_trusted(void){return true;}
static product_valve_state_t poll_valve(void){return status;}
static bool submit_valve_checked(product_valve_command_t c,uint32_t session){
    assert(session==w.manual_session && session==7);
    assert(c==PRODUCT_VALVE_ON || c==PRODUCT_VALVE_OFF);
    sends++;status=PRODUCT_VALVE_PENDING;return true;
}
gmr_water_t gmr_water_read(uint64_t t){(void)t;return w;}
#include "cabinet_port.h"
bool comm_cabinet_water(const char *id,const char *a){return id && a && !strcmp(id,"R503") && !strcmp(a,"S31/O3");}
void comm_cabinet_watch(const char *i,const char *a){(void)i;(void)a;}
comm_output_t comm_cabinet_read(const char *i,const char *a){(void)i;(void)a;return (comm_output_t){0};}
bool comm_cabinet_set(const char *i,const char *a,bool on,uint32_t session){(void)session;(void)i;(void)a;(void)on;assert(0);return false;}
#define T "R503","S31/O3"
int main(void){
    status=PRODUCT_VALVE_READY;
    cabinet_port.watch(T);
    assert(!cabinet_port.submit(T,true,0));
    w.state=GMR_WATER_LIVE;w.received_ms=now;w.relay=GMR_RELAY_ON;
    w.gateway.ready=GMR_GUARD_YES;
    w.gateway.locked=w.gateway.lock_pending=w.gateway.open_pending=w.gateway.open_permitted=GMR_GUARD_NO;
    w.protection=GMR_PROTECTION_DISARMED;
    assert(!cabinet_port.submit(T,false,0) && !sends);
    w.manual_session=7;
    assert(cabinet_port.poll(T).session==7);
    assert(!cabinet_port.submit(T,false,6) && !sends);
    assert(cabinet_port.submit(T,false,7) && sends==1);
    assert(!cabinet_port.submit(T,false,7));
    w.relay=GMR_RELAY_OFF;
    status=PRODUCT_VALVE_OBSERVED;
    assert(cabinet_port.poll(T).status==CAB_RELAY_OBSERVED);
    assert(!cabinet_port.submit(T,true,7));
    w.gateway.locked=w.gateway.hmi_open_permitted=GMR_GUARD_YES;
    w.valid=GMR_WATER_FLOW;
    w.leak=w.group_leak=GMR_WATER_DRY;
    w.protection=GMR_PROTECTION_ARMED;
    assert(!cabinet_port.submit(T,true,7));
    w.protection=GMR_PROTECTION_DISARMED;
    w.flow_lpm=1;
    assert(!cabinet_port.submit(T,true,7));
    w.flow_lpm=0;now+=15000;
    assert(!cabinet_port.submit(T,true,7));
    w.received_ms=now;
    assert(cabinet_port.submit(T,true,7) && sends==2);
    cabinet_port.watch(NULL,NULL);
    return 0;
}
""",encoding="utf-8")
            inc=["-I"+str(components/i) for i in ("application/gui_framework","platform_services/system_manager/private","communication/include","gmr/include")]
            subprocess.run(shlex.split(os.environ.get("CC","cc"))+["-std=c11","-Wall","-Werror",*inc,str(src),"-o",str(out)],check=True)
            subprocess.run([str(out)],check=True)
