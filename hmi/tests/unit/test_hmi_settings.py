"""Host tests for the settings transaction and persisted record format."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

MAIN=Path(__file__).resolve().parents[3]/"hmi/firmware/components/platform_services/configuration"

class SettingsTests(unittest.TestCase):
    def test_settings_transaction(self):
        src=r"""
#include <assert.h>
#include "hmi_settings_model.h"
static bool save(void *context,hmi_settings_t value){
    (void)value;
    return *(bool *)context;
}
int main(void){
    hmi_settings_t defaults={30,600,false},decoded;
    assert(hmi_settings_valid(defaults));
    assert(!hmi_settings_valid((hmi_settings_t){0,600,false}));
    assert(!hmi_settings_valid((hmi_settings_t){3601,600,false}));
    assert(!hmi_settings_valid((hmi_settings_t){30,86401,false}));
    assert(hmi_settings_unpack(hmi_settings_pack(defaults),&decoded));
    assert(decoded.auto_seconds==30 && decoded.manual_seconds==600);
    assert(!hmi_settings_unpack(0,&decoded));
    assert(!hmi_settings_unpack(hmi_settings_pack((hmi_settings_t){0,600,false}),&decoded));
    hmi_settings_session_t s={.effective=defaults};
    hmi_settings_begin(&s);
    assert(s.open && s.draft.auto_seconds==30);
    hmi_settings_adjust(&s,HMI_SETTING_AUTO,10);
    hmi_settings_adjust(&s,HMI_SETTING_MANUAL,-60);
    assert(s.draft.auto_seconds==40 && s.draft.manual_seconds==540);
    assert(s.effective.auto_seconds==30);
    bool ok=false;
    assert(hmi_settings_apply(&s,save,&ok)==HMI_SETTINGS_SAVE_FAILED);
    assert(s.open && s.effective.auto_seconds==30);
    hmi_settings_discard(&s);
    assert(!s.open && s.draft.auto_seconds==30);
    hmi_settings_begin(&s);
    hmi_settings_adjust(&s,HMI_SETTING_AUTO,-100000);
    hmi_settings_adjust(&s,HMI_SETTING_MANUAL,100000);
    assert(s.draft.auto_seconds==1 && s.draft.manual_seconds==86400);
    ok=true;
    assert(hmi_settings_apply(&s,save,&ok)==HMI_SETTINGS_APPLIED);
    assert(!s.open && s.effective.auto_seconds==1 && s.effective.manual_seconds==86400);
    assert(hmi_settings_apply(&s,save,&ok)==HMI_SETTINGS_NOT_OPEN);
    hmi_settings_begin(&s);
    s.draft.manual_seconds=0;
    assert(hmi_settings_apply(&s,save,&ok)==HMI_SETTINGS_INVALID);
    assert(s.open && s.effective.manual_seconds==86400);
    hmi_settings_discard(&s);
    assert(s.draft.manual_seconds==86400);
    return 0;
}
"""
        run(src)

    def test_battery_node_setting(self):
        src=r"""
#include <assert.h>
#include "hmi_settings_model.h"
static bool save(void *context,hmi_settings_t value){
    *(hmi_settings_t *)context=value;
    return true;
}
int main(void){
    hmi_settings_t decoded;
    /* Version 1 records (before the battery setting) still load: battery off. */
    const uint64_t v1=(UINT64_C(1)<<48)|(UINT64_C(45)<<32)|900u;
    decoded.battery_node=true;
    assert(hmi_settings_unpack(v1,&decoded));
    assert(decoded.auto_seconds==45 && decoded.manual_seconds==900 && !decoded.battery_node);
    /* Version 2 round trip, both battery states, at the range limits. */
    const hmi_settings_t on={3600,86400,true},off={1,1,false};
    assert(hmi_settings_unpack(hmi_settings_pack(on),&decoded));
    assert(decoded.auto_seconds==3600 && decoded.manual_seconds==86400 && decoded.battery_node);
    assert(hmi_settings_unpack(hmi_settings_pack(off),&decoded));
    assert(decoded.auto_seconds==1 && decoded.manual_seconds==1 && !decoded.battery_node);
    /* Unknown versions and reserved bits are rejected, not guessed. */
    assert(!hmi_settings_unpack((UINT64_C(3)<<48)|(UINT64_C(30)<<32)|600u,&decoded));
    assert(!hmi_settings_unpack(hmi_settings_pack(on)|(UINT64_C(1)<<30),&decoded));
    assert(!hmi_settings_unpack((UINT64_C(1)<<48)|(UINT64_C(30)<<32)|(UINT64_C(1)<<31)|600u,&decoded));
    /* The battery switch is part of the same Apply/Cancel transaction. */
    hmi_settings_t stored={0,0,false};
    hmi_settings_session_t s={.effective={30,600,false}};
    hmi_settings_set_battery_node(&s,true);
    assert(!s.effective.battery_node && !s.draft.battery_node);  /* not open */
    hmi_settings_begin(&s);
    hmi_settings_set_battery_node(&s,true);
    assert(s.draft.battery_node && !s.effective.battery_node);
    hmi_settings_discard(&s);
    assert(!s.draft.battery_node && !s.effective.battery_node);
    hmi_settings_begin(&s);
    hmi_settings_set_battery_node(&s,true);
    assert(hmi_settings_apply(&s,save,&stored)==HMI_SETTINGS_APPLIED);
    assert(s.effective.battery_node && stored.battery_node && stored.auto_seconds==30);
    return 0;
}
"""
        run(src)

def run(src):
    with tempfile.TemporaryDirectory() as tmp:
        p=Path(tmp)/"test.c"
        exe=Path(tmp)/("test.exe" if os.name=="nt" else "test")
        p.write_text(src,encoding="utf-8")
        cmd=shlex.split(os.environ.get("CC","cc"))+[
            "-std=c99","-Wall","-Wextra","-Werror","-pedantic",
            "-I",str(MAIN),str(p),"-o",str(exe)]
        subprocess.run(cmd,check=True)
        subprocess.run([str(exe)],check=True)
