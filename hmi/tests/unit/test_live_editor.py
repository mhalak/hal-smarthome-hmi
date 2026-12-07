"""Live editor owns draft and credentials; storage injected for host tests."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2] / "firmware/components"
CFG = ROOT / "platform_services/configuration"
BSP = ROOT / "bsp/storage"


class LiveEditorTests(unittest.TestCase):
    def test_gui_wiring(self):
        ui = (ROOT / "application/gui_framework/product_ui.c").read_text()
        root = (ROOT / "platform_services/system_manager/system_manager.c").read_text()
        self.assertIn('action_button(actions,"Communication",180,open_communication,NULL)', ui)
        self.assertIn("lv_textarea_set_password_mode(field,true)", ui)
        self.assertIn("lv_textarea_set_password_show_time(field,0)", ui)
        self.assertIn("if(communication_open)discard_communication()", ui)
        self.assertIn("if(is_secret_field(i))", ui)
        self.assertEqual(ui.count("hmi_live_editor_apply()"), 1)
        self.assertLess(root.index("hmi_live_config_load(hmi_storage_comm_nvs()"),
                        root.index("graphics_start(create_ui"))
        self.assertLess(root.index("hmi_live_editor_bind(hmi_storage_comm_nvs()"),
                        root.index("graphics_start(create_ui"))

    def test_editor(self):
        source = r"""
#include "hmi_live_editor.h"
#include <assert.h>
#include <string.h>
static hmi_live_config_t saved;
static size_t length;
static unsigned writes;
static int mode;
static hmi_storage_result_t read_record(void *ctx,const char *ns,const char *key,uint8_t *out,size_t cap,size_t *n){
    (void)ctx;(void)ns;(void)key;
    if(mode==3)return HMI_STORAGE_UNAVAILABLE;
    if(!length)return HMI_STORAGE_NOT_FOUND;
    *n=length;if(cap<length)return HMI_STORAGE_BUFFER_TOO_SMALL;
    memcpy(out,&saved,length);return HMI_STORAGE_OK;
}
static hmi_storage_result_t commit_record(void *ctx,const char *ns,const char *key,const uint8_t *data,size_t n){
    (void)ctx;(void)ns;(void)key;writes++;
    if(mode!=1){memcpy(&saved,data,n);length=n;}
    if(mode==2)saved.version[0]='X';
    return HMI_STORAGE_COMMIT_UNKNOWN;
}
static void fill(void){
    assert(hmi_live_editor_set(HMI_LIVE_WIFI_SSID,"Example"));
    assert(hmi_live_editor_set(HMI_LIVE_WIFI_PASS,"example-password"));
    assert(hmi_live_editor_set(HMI_LIVE_MQTT_URI,"mqtts://example.org"));
    assert(hmi_live_editor_set(HMI_LIVE_MQTT_USER,"reader"));
    assert(hmi_live_editor_set(HMI_LIVE_MQTT_PASS,"example-secret"));
    assert(hmi_live_editor_set(HMI_LIVE_TOPIC_HB,"example/hb"));
    assert(hmi_live_editor_set(HMI_LIVE_TOPIC_PV,"example/pv"));
    assert(hmi_live_editor_set(HMI_LIVE_TOPIC_GRID,"example/grid"));
    assert(hmi_live_editor_set(HMI_LIVE_TOPIC_HOUSE,"example/house"));
}
int main(void){
    const hmi_storage_port_t port={NULL,read_record,commit_record};
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_FAILED);
    hmi_live_editor_bind(&port);
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_ABSENT);
    assert(!strcmp(hmi_live_editor_text(HMI_LIVE_HEARTBEAT_MS),"30000"));
    assert(hmi_live_editor_apply()==HMI_LIVE_EDIT_INVALID && !writes);
    fill();
    assert(!strcmp(hmi_live_editor_text(HMI_LIVE_WIFI_PASS),""));
    assert(!strcmp(hmi_live_editor_text(HMI_LIVE_MQTT_PASS),""));
    assert(hmi_live_editor_has_secret(HMI_LIVE_WIFI_PASS));
    hmi_live_editor_cancel();assert(!writes);
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_ABSENT);
    fill();
    assert(!hmi_live_editor_set(HMI_LIVE_MQTT_CID,"123456789012345678901234567890123"));
    assert(!hmi_live_editor_set(HMI_LIVE_MQTT_CID,"line\nbreak"));
    assert(hmi_live_editor_apply()==HMI_LIVE_EDIT_SAVED&&writes==1);
    assert(!hmi_live_editor_set(HMI_LIVE_MQTT_USER,"another"));
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_LOADED);
    assert(!strcmp(hmi_live_editor_text(HMI_LIVE_WIFI_SSID),"Example"));
    assert(hmi_live_editor_has_secret(HMI_LIVE_MQTT_PASS));
    assert(hmi_live_editor_set(HMI_LIVE_MQTT_PASS,"new-temporary-secret"));
    assert(hmi_live_editor_set(HMI_LIVE_MQTT_PASS,"")); /* keep existing */
    assert(hmi_live_editor_set(HMI_LIVE_MQTT_USER,"another"));
    mode=1;
    assert(hmi_live_editor_apply()==HMI_LIVE_EDIT_RETRY&&writes==2);
    assert(!strcmp(saved.mqtt_user,"reader"));
    mode=0;
    assert(hmi_live_editor_apply()==HMI_LIVE_EDIT_SAVED&&writes==3);
    assert(!strcmp(saved.mqtt_user,"another")&&!strcmp(saved.mqtt_pass,"example-secret"));
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_LOADED);
    assert(hmi_live_editor_set(HMI_LIVE_MQTT_USER,"changed"));
    mode=2;
    assert(hmi_live_editor_apply()==HMI_LIVE_EDIT_RECOVERY&&writes==4);
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_FAILED);
    assert(hmi_live_editor_apply()==HMI_LIVE_EDIT_RECOVERY&&writes==4);
    assert(!hmi_live_editor_set(HMI_LIVE_TOPIC_PV,"new"));
    mode=3;
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_FAILED);
    hmi_live_editor_cancel();
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)
            src, exe = p / "test.c", p / "test"
            src.write_text(source)
            subprocess.run(shlex.split(os.environ.get("CC", "cc")) +
                ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                 "-I", str(BSP), "-I", str(CFG), str(src), str(BSP / "storage_port.c"),
                 str(CFG / "hmi_record_store.c"), str(CFG / "hmi_live_config.c"),
                 str(CFG / "hmi_live_editor.c"), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
