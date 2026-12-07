"""Host tests for the shared navigation state machine."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

MAIN=Path(__file__).resolve().parents[3]/"hmi/firmware/components/application/navigation"

class NavigationTests(unittest.TestCase):
    def test_auto_manual_and_wrap(self):
        src=r"""
#include <assert.h>
#include <stdint.h>
#include "hmi_navigation.h"
int main(void){
    hmi_nav_t n;
    assert(!hmi_nav_init(&n,0,30000,600000,0));
    assert(!hmi_nav_init(&n,3,0,600000,0));
    assert(hmi_nav_init(&n,3,30000,600000,0));
    assert(n.mode==HMI_NAV_AUTO && n.page==0);
    assert(!hmi_nav_tick(&n,29999));
    assert(hmi_nav_tick(&n,30000) && n.page==1);
    hmi_nav_move(&n,-1,31000);
    assert(n.mode==HMI_NAV_MANUAL && n.page==0);
    hmi_nav_move(&n,-1,32000);
    assert(n.page==2);
    assert(!hmi_nav_tick(&n,60000));
    hmi_nav_note_input(&n,600000);
    assert(!hmi_nav_tick(&n,1199999));
    assert(hmi_nav_tick(&n,1200000) && n.mode==HMI_NAV_AUTO && n.page==2);
    assert(!hmi_nav_tick(&n,1229999));
    assert(hmi_nav_tick(&n,1230000) && n.page==0);
    assert(hmi_nav_init(&n,3,2000,5000,UINT32_MAX-999));
    assert(!hmi_nav_tick(&n,999));
    assert(hmi_nav_tick(&n,1000) && n.page==1);
    hmi_nav_move(&n,1,1100);
    assert(n.page==2 && n.mode==HMI_NAV_MANUAL);
    hmi_nav_observe_activity(&n,5000,100);
    assert(!hmi_nav_tick(&n,9899));
    assert(hmi_nav_tick(&n,9900) && n.mode==HMI_NAV_AUTO);
    assert(hmi_nav_init(&n,1,1000,2000,0));
    hmi_nav_move(&n,-1,100);
    assert(n.page==0 && n.mode==HMI_NAV_MANUAL);
    assert(hmi_nav_init(&n,3,2000,5000,0));
    hmi_nav_set_auto_page(&n,0);
    assert(!hmi_nav_tick(&n,10000) && n.page==0);
    hmi_nav_select(&n,2,10001);
    assert(n.mode==HMI_NAV_MANUAL && n.page==2);
    hmi_nav_select(&n,3,10002);
    assert(n.page==2 && n.anchor==10001);
    assert(!hmi_nav_tick(&n,15000));
    assert(hmi_nav_tick(&n,15001) && n.mode==HMI_NAV_AUTO && n.page==0);
    assert(!hmi_nav_tick(&n,25000) && n.page==0);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/"test.c"
            exe=Path(tmp)/("test.exe" if os.name=="nt" else "test")
            p.write_text(src,encoding="utf-8")
            cmd=shlex.split(os.environ.get("CC","cc"))+[
                "-std=c99","-Wall","-Wextra","-Werror","-pedantic",
                "-I",str(MAIN),str(p),"-o",str(exe)]
            subprocess.run(cmd,check=True)
            subprocess.run([str(exe)],check=True)
