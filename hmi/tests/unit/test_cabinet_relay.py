"""Relay popup policy independent of the GUI and communication layers."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest


CAB = Path(__file__).resolve().parents[2] / "firmware/components/application/cabinet"


class RelayControlTest(unittest.TestCase):
    def test_guarded_output_and_feedback(self):
        with tempfile.TemporaryDirectory() as td:
            code = Path(td)/"test.c"
            code.write_text(r'''
#undef NDEBUG
#include <assert.h>
#include "cabinet_control.h"

int main(void)
{
    cab_record_t lamp={.id="R71",.relay="R71",.address="S9/O21"};
    assert(cab_relay_target(&lamp));
    assert(!cab_relay_target(NULL));
    cab_record_t v=lamp;
    v.input=true; assert(!cab_relay_target(&v));
    v=lamp; v.spare=true; assert(!cab_relay_target(&v));
    v=lamp; v.issue=true; assert(cab_relay_target(&v));
    v=lamp; v.warning="Investigate"; assert(!cab_relay_target(&v));
    v=lamp; v.address_only=true; assert(cab_relay_target(&v));
    v=lamp; v.id="R72"; assert(!cab_relay_target(&v));
    v=lamp; v.relay=NULL; assert(!cab_relay_target(&v));
    const char *invalid[]={NULL,"","?","S/O1","S9/I21","S0/O21","S9/O0","S248/O1",
                           "S9/O65536","S9/O0001","S9/O21x"};
    for(size_t i=0;i<sizeof invalid/sizeof invalid[0];i++){
        v=lamp; v.address=invalid[i];
        assert(!cab_relay_target(&v));
    }
    cab_relay_state_t s={.known=true,.allow_on=true,.allow_off=true};
    const cab_relay_status_t blocked[]={CAB_RELAY_UNMAPPED,CAB_RELAY_DISABLED,CAB_RELAY_OFFLINE,
        CAB_RELAY_WAITING,CAB_RELAY_PENDING,CAB_RELAY_REJECTED,CAB_RELAY_UNCONFIRMED,CAB_RELAY_PROTECTED};
    for(size_t i=0;i<sizeof blocked/sizeof blocked[0];i++){
        s.status=blocked[i];
        assert(!cab_relay_can_set(s,true) && !cab_relay_can_set(s,false));
    }
    s.status=CAB_RELAY_READY;
    assert(cab_relay_can_set(s,true) && !cab_relay_can_set(s,false));
    s.allow_on=false;
    assert(!cab_relay_can_set(s,true));
    s.status=CAB_RELAY_OBSERVED;
    s.on=true;
    assert(cab_relay_can_set(s,false) && !cab_relay_can_set(s,true));
    s.known=false;
    assert(!cab_relay_can_set(s,false));
    s.status=CAB_RELAY_READY;
    s.cached=true;
    assert(cab_relay_can_set(s,false) && !cab_relay_can_set(s,true));
    s.allow_off=false;
    assert(!cab_relay_can_set(s,false));
    s.on=false;
    s.allow_on=true;
    assert(cab_relay_can_set(s,true));
    s.status=CAB_RELAY_PROTECTED;
    assert(!cab_relay_can_set(s,true));
    s.status=CAB_RELAY_READY;
    s.cached=false;
    s.known=true;
    s.on=true;
    s.allow_off=false;
    assert(!cab_relay_can_set(s,false));
    return 0;
}
''', encoding="utf-8")
            exe = Path(td)/("test.exe" if os.name == "nt" else "test")
            subprocess.run(shlex.split(os.environ.get("CC","cc"))+[
                "-std=c99","-Wall","-Wextra","-Werror","-pedantic","-I",str(CAB),
                str(code),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
