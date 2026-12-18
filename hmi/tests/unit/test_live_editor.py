"""Live editor owns draft and credentials; storage injected for host tests."""
import os
import sys
from zlib import crc32
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2] / "firmware/components"
CFG = ROOT / "platform_services/configuration"
BSP = ROOT / "bsp/storage"
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools"))
from live_device_import import encode_import
from live_device_backup import decode_record



class LiveEditorTests(unittest.TestCase):
    def test_gui_wiring(self):
        product = (ROOT / "application/gui_framework/product_ui.c").read_text()
        settings = (ROOT / "application/settings/settings_view.c").read_text()
        ui = (ROOT / "application/settings/connection_view.c").read_text()
        self.assertNotIn("hmi_live_editor", product)
        self.assertNotIn("hmi_settings_store", product)
        self.assertNotIn("hmi_live_editor", settings)
        self.assertIn("settings_view_dismiss();", product)
        self.assertIn("connection_view_dismiss();", settings)
        root = (ROOT / "platform_services/system_manager/system_manager.c").read_text()
        self.assertIn('action_button(actions,"Communication",180,open_communication,NULL)', ui)
        self.assertIn("lv_textarea_set_password_mode(field,true)", ui)
        self.assertIn("lv_textarea_set_password_show_time(field,0)", ui)
        self.assertIn("hmi_live_editor_cancel();", ui)
        self.assertIn("if(is_secret_field(i))", ui)
        self.assertEqual(ui.count("hmi_live_editor_apply_group(group)"), 1)
        self.assertIn('action_button(actions,"Sensors",130,open_communication', ui)
        self.assertLess(root.index("hmi_live_config_load(hmi_storage_comm_nvs()"),
                        root.index("graphics_start(create_ui"))
        self.assertLess(root.index("hmi_live_editor_bind(hmi_storage_comm_nvs()"),
                        root.index("graphics_start(create_ui"))

    def test_split_keyboard_layout(self):
        import re
        import json
        import string
        ui = (ROOT / "application/gui_framework/hmi_split_keyboard.c").read_text()
        def keys(name):
            body = re.search(r"\b" + name + r"\[\]\s*=\s*\{(.*?)\};", ui, re.S).group(1)
            return [json.loads(x) for x in re.findall(r'"(?:\\.|[^"\\])*"', body)]
        lower, upper, symbols, numeric = (keys(name) for name in (
            "communication_keys_lower", "communication_keys_upper",
            "communication_keys_symbols", "communication_keys_numeric"))
        self.assertEqual(lower[:10], list("qwertyuiop"))
        self.assertEqual(upper[:10], list("QWERTYUIOP"))
        for key in "_/:@=":
            self.assertIn(key, lower)
            self.assertIn(key, upper)
        for key in "0123456789.,+-:":
            self.assertIn(key, numeric)
        self.assertTrue(set(string.printable[:95]) <= set(lower + upper + symbols + numeric))
        self.assertIn("set_letters(kb,communication_keys_lower,communication_ctrl_letters)", ui)
        self.assertNotIn("lv_keyboard_set_map(", ui)  # library mode maps are global
        self.assertIn("lv_buttonmatrix_set_map(kb->numbers,communication_keys_numeric)", ui)
        self.assertIn("lv_obj_t *field=kb->field", ui)
        self.assertIn("kb->field=NULL", ui)
        self.assertIn("lv_textarea_add_text(field,key)", ui)
        self.assertIn("lv_obj_add_flag(kb->row,LV_OBJ_FLAG_HIDDEN)", ui)
        self.assertIn("lv_obj_remove_flag(kb->row,LV_OBJ_FLAG_HIDDEN)", ui)
        for view in ("settings/connection_view.c", "gui_framework/gmr_explorer_view.c", "cabinet/cabinet_overview.c"):
            source = (ROOT / "application" / view).read_text()
            self.assertIn("hmi_split_keyboard_create(", source)
            self.assertIn("hmi_split_keyboard_show(", source)
            self.assertIn("hmi_split_keyboard_hide(", source)
            self.assertNotIn("lv_keyboard_create(", source)

    def test_editor(self):
        source = r"""
#include "hmi_live_editor.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static hmi_live_config_t saved;
static hmi_live_config_t pending;
static size_t length, pending_length;
static unsigned writes;
static int mode;
static hmi_storage_result_t read_record(void *ctx,const char *ns,const char *key,uint8_t *out,size_t cap,size_t *n){
    (void)ctx;(void)ns;
    if(!strcmp(key,"live_pending")){
        if(!pending_length)return HMI_STORAGE_NOT_FOUND;
        *n=pending_length;
        if(cap<pending_length)return HMI_STORAGE_BUFFER_TOO_SMALL;
        memcpy(out,&pending,pending_length);
        return HMI_STORAGE_OK;
    }
    if(mode==3)return HMI_STORAGE_UNAVAILABLE;
    if(!length)return HMI_STORAGE_NOT_FOUND;
    *n=length;if(cap<length)return HMI_STORAGE_BUFFER_TOO_SMALL;
    memcpy(out,&saved,length);return HMI_STORAGE_OK;
}
static hmi_storage_result_t commit_record(void *ctx,const char *ns,const char *key,const uint8_t *data,size_t n){
    (void)ctx;(void)ns;writes++;
    if(!strcmp(key,"live_pending")){
        if(mode!=1){memcpy(&pending,data,n);pending_length=n;}
        return HMI_STORAGE_COMMIT_UNKNOWN;
    }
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
    assert(hmi_live_editor_set(HMI_LIVE_TOPIC_ENERGY,"example/energy"));
}
static int scan(bool start,char (*ssids)[33],size_t count){
    if(start)return -2;
    if(!ssids || !count)return 0;
    strcpy(ssids[0],"Example");
    return 1;
}
static hmi_live_test_result_t test_link(hmi_live_test_t connection){
    if(connection==HMI_TEST_WIFI)return HMI_TEST_CONNECTED;
    if(connection==HMI_TEST_MQTT)return HMI_TEST_DISCONNECTED;
    return HMI_TEST_UNAVAILABLE;
}
static const uint8_t *input;
static size_t available;
static int receive(uint8_t *out,size_t cap){
    if(!out){available=0;return 0;}
    size_t n=available<cap?available:cap;
    if(n>31)n=31;
    if(n){memcpy(out,input,n);input+=n;available-=n;}
    return (int)n;
}
static hmi_import_result_t stream(const uint8_t *data,size_t size){
    assert(hmi_import_start());
    input=data;available=size;
    hmi_import_result_t r;
    unsigned ms=0;
    do {r=hmi_import_poll(ms);ms+=25;} while(r==HMI_IMPORT_WAIT && ms<31000);
    return r;
}
int main(int argc,char **argv){
    assert(argc==4);
    FILE *file=fopen(argv[1],"rb"); assert(file);
    uint8_t frame[HMI_LIVE_IMPORT_SIZE];
    assert(fread(frame,1,sizeof frame,file)==sizeof frame); fclose(file);
    uint8_t bad[HMI_LIVE_IMPORT_SIZE];
    file=fopen(argv[2],"rb"); assert(file);
    assert(fread(bad,1,sizeof bad,file)==sizeof bad); fclose(file);
    /* A frame holding an older V2 record (HLC2): connection settings only, no topic. */
    uint8_t legacy[HMI_LIVE_IMPORT_V2_SIZE];
    file=fopen(argv[3],"rb"); assert(file);
    assert(fread(legacy,1,sizeof legacy,file)==sizeof legacy); fclose(file);
    char ssid[1][33];
    assert(hmi_live_editor_scan(true,NULL,0)==-1);
    hmi_live_editor_bind_scanner(scan);
    assert(hmi_live_editor_scan(true,NULL,0)==-2);
    assert(hmi_live_editor_scan(false,ssid,1)==1 && !strcmp(ssid[0],"Example"));
    assert(hmi_live_editor_test(HMI_TEST_WIFI)==HMI_TEST_UNAVAILABLE);
    hmi_live_editor_bind_test(test_link);
    assert(hmi_live_editor_test(HMI_TEST_WIFI)==HMI_TEST_CONNECTED);
    assert(hmi_live_editor_test(HMI_TEST_MQTT)==HMI_TEST_DISCONNECTED);
    assert(hmi_live_editor_test(HMI_TEST_MODBUS)==HMI_TEST_UNAVAILABLE);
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
    assert(hmi_live_editor_set(HMI_LIVE_MQTT_PASS,"")); /* a different account starts without a password */
    mode=1;
    assert(hmi_live_editor_apply()==HMI_LIVE_EDIT_RETRY&&writes==2);
    assert(!strcmp(saved.mqtt_user,"reader"));
    mode=0;
    assert(hmi_live_editor_apply()==HMI_LIVE_EDIT_SAVED&&writes==3);
    assert(!strcmp(saved.mqtt_user,"another")&&!saved.mqtt_pass[0]);
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_LOADED);
    assert(hmi_live_editor_set(HMI_LIVE_MQTT_USER,"changed"));
    mode=2;
    assert(hmi_live_editor_apply()==HMI_LIVE_EDIT_RECOVERY&&writes==4);
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_FAILED);
    assert(hmi_live_editor_apply()==HMI_LIVE_EDIT_RECOVERY&&writes==4);
    assert(!hmi_live_editor_set(HMI_LIVE_TOPIC_ENERGY,"new"));
    mode=3;
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_FAILED);
    hmi_live_editor_cancel();
    mode=0; length=0;
    assert(!hmi_live_editor_stage_import(frame,sizeof frame));
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_ABSENT);
    fill();
    assert(!hmi_live_editor_stage_import(NULL,sizeof frame));
    assert(!hmi_live_editor_stage_import(frame,sizeof frame-1));
    assert(!hmi_live_editor_stage_import(legacy,sizeof legacy-1));
    assert(hmi_live_editor_stage_import(legacy,sizeof legacy));
    assert(!strcmp(hmi_live_editor_text(HMI_LIVE_WIFI_SSID),"Imported") && !*hmi_live_editor_text(HMI_LIVE_TOPIC_ENERGY));
    hmi_live_editor_cancel();
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_ABSENT);
    fill();
    assert(!hmi_live_editor_stage_import(bad,sizeof bad)); /* valid CRC, noncanonical */
    frame[0]^=1;
    assert(!hmi_live_editor_stage_import(frame,sizeof frame));
    frame[0]^=1;
    frame[10]^=1;
    assert(!hmi_live_editor_stage_import(frame,sizeof frame));
    frame[10]^=1;
    assert(!strcmp(hmi_live_editor_text(HMI_LIVE_WIFI_SSID),"Example"));
    assert(!hmi_import_start());
    hmi_import_bind(receive);
    assert(stream(frame,0)==HMI_IMPORT_TIMEOUT);
    assert(stream(frame,sizeof frame-1)==HMI_IMPORT_TIMEOUT);
    assert(stream(bad,sizeof bad)==HMI_IMPORT_ERROR);
    uint8_t extra[sizeof frame+1]={0};memcpy(extra,frame,sizeof frame);
    assert(stream(extra,sizeof extra)==HMI_IMPORT_ERROR);
    assert(hmi_import_start());
    input=frame;available=sizeof frame;
    assert(hmi_import_poll(50)==HMI_IMPORT_WAIT);
    hmi_import_stop();
    assert(hmi_import_poll(100)==HMI_IMPORT_ERROR);
    assert(!strcmp(hmi_live_editor_text(HMI_LIVE_WIFI_SSID),"Example"));
    assert(stream(legacy,sizeof legacy)==HMI_IMPORT_READY);
    assert(stream(frame,sizeof frame)==HMI_IMPORT_READY);
    assert(writes==4 && !strcmp(hmi_live_editor_text(HMI_LIVE_WIFI_SSID),"Imported"));
    assert(!strcmp(hmi_live_editor_text(HMI_LIVE_WIFI_PASS),""));
    hmi_live_editor_cancel(); assert(writes==4);
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_ABSENT);
    assert(stream(frame,sizeof frame)==HMI_IMPORT_READY);
    assert(hmi_live_editor_set(HMI_LIVE_WIFI_PASS,""));
    assert(hmi_live_editor_set(HMI_LIVE_MQTT_PASS,""));
    assert(hmi_live_editor_apply()==HMI_LIVE_EDIT_SAVED && writes==5);
    assert(!strcmp(saved.wifi_pass,"imported-password") && !strcmp(saved.mqtt_pass,"imported-secret"));
    strcpy(saved.mqtt_pass,"previous-secret");
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_LOADED);
    assert(hmi_live_editor_stage_import(frame,sizeof frame));
    assert(hmi_live_editor_set(HMI_LIVE_MQTT_PASS,"temporary"));
    assert(hmi_live_editor_set(HMI_LIVE_MQTT_PASS,""));
    assert(hmi_live_editor_apply()==HMI_LIVE_EDIT_SAVED && writes==6);
    assert(!strcmp(saved.mqtt_pass,"imported-secret"));

    mode=0; length=0; pending_length=0;
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_ABSENT);
    fill(); /* Unsaved MQTT fields must not be committed by Wi-Fi Apply. */
    assert(hmi_live_editor_apply_section(true)==HMI_LIVE_EDIT_SAVED);
    assert(!length && pending_length==sizeof pending && !pending.mqtt_user[0]);
    assert(hmi_live_editor_saved(true) && !hmi_live_editor_saved(false));
    hmi_live_editor_cancel();
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_LOADED);
    assert(!strcmp(hmi_live_editor_text(HMI_LIVE_WIFI_SSID),"Example"));
    assert(hmi_live_editor_has_secret(HMI_LIVE_WIFI_PASS));
    assert(!*hmi_live_editor_text(HMI_LIVE_MQTT_URI));
    fill();
    assert(hmi_live_editor_apply_section(false)==HMI_LIVE_EDIT_SAVED);
    assert(hmi_live_config_valid(&saved) && hmi_live_editor_saved(false));
    assert(hmi_live_editor_set(HMI_LIVE_WIFI_SSID,"Different"));
    assert(hmi_live_editor_set(HMI_LIVE_WIFI_PASS,""));
    assert(hmi_live_editor_apply_section(true)==HMI_LIVE_EDIT_INVALID);
    assert(!strcmp(saved.wifi_ssid,"Example"));
    assert(hmi_live_editor_set(HMI_LIVE_WIFI_PASS,"different-password"));
    mode=1;
    assert(hmi_live_editor_apply_section(true)==HMI_LIVE_EDIT_RETRY);
    mode=0;
    assert(hmi_live_editor_apply_section(true)==HMI_LIVE_EDIT_SAVED);
    assert(!strcmp(saved.mqtt_user,"reader") && !strcmp(saved.wifi_ssid,"Different"));
    hmi_live_editor_cancel();

    length=0; pending_length=0;
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_ABSENT);
    fill();
    assert(hmi_live_editor_apply_section(false)==HMI_LIVE_EDIT_SAVED);
    assert(!length && !pending.wifi_ssid[0] && hmi_live_editor_saved(false));
    hmi_live_editor_cancel();
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_LOADED);
    fill();
    assert(hmi_live_editor_apply_section(true)==HMI_LIVE_EDIT_SAVED);
    assert(hmi_live_config_valid(&saved) && hmi_live_editor_saved(true));
    hmi_live_editor_cancel();

    length=0; pending_length=0;
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_ABSENT);
    fill();
    assert(hmi_live_editor_apply_group(HMI_LIVE_EDIT_SENSORS)==HMI_LIVE_EDIT_SAVED);
    assert(!length && pending.t_energy[0] && !pending.mqtt_uri[0]);
    hmi_live_editor_cancel();
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_LOADED);
    assert(hmi_live_editor_set(HMI_LIVE_MQTT_URI,"mqtt://broker.example:1883"));
    assert(hmi_live_editor_apply_group(HMI_LIVE_EDIT_MQTT)==HMI_LIVE_EDIT_SAVED);
    assert(!length && pending.t_energy[0] && pending.mqtt_uri[0]);
    hmi_live_editor_cancel();

    length=0; pending_length=0;
    assert(hmi_live_editor_begin()==HMI_LIVE_CONFIG_ABSENT);
    assert(hmi_live_editor_stage_import(frame,sizeof frame));
    assert(hmi_live_editor_set(HMI_LIVE_WIFI_PASS,""));
    assert(hmi_live_editor_apply_group(HMI_LIVE_EDIT_WIFI)==HMI_LIVE_EDIT_SAVED);
    assert(!length && !strcmp(pending.wifi_pass,"imported-password") && !pending.mqtt_uri[0]);
    assert(hmi_live_editor_set(HMI_LIVE_MQTT_PASS,""));
    assert(hmi_live_editor_apply_group(HMI_LIVE_EDIT_MQTT)==HMI_LIVE_EDIT_SAVED);
    assert(!strcmp(saved.mqtt_pass,"imported-secret") && !saved.t_energy[0]);
    assert(hmi_live_editor_apply_group(HMI_LIVE_EDIT_SENSORS)==HMI_LIVE_EDIT_SAVED);
    assert(!strcmp(saved.t_energy,"imported/energy"));
    hmi_live_editor_cancel();
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)
            src, exe = p / "test.c", p / ("test.exe" if os.name == "nt" else "test")
            src.write_text(source)
            subprocess.run(shlex.split(os.environ.get("CC", "cc")) +
                ["-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                 "-I", str(BSP), "-I", str(CFG), str(src), str(BSP / "storage_port.c"),
                 str(CFG / "hmi_record_store.c"), str(CFG / "hmi_live_config.c"),
                 str(CFG / "hmi_live_editor.c"), str(CFG / "hmi_live_import.c"), "-o", str(exe)], check=True)
            frame = encode_import(dict(wifi_ssid="Imported", wifi_pass="imported-password",
                mqtt_uri="mqtts://broker.example", mqtt_user="reader", mqtt_pass="imported-secret",
                t_energy="imported/energy"))
            self.assertEqual(len(frame), 501)
            self.assertEqual(frame[4:8], b"HLC3")
            self.assertEqual(decode_record(frame[4:-4])["wifi_ssid"], "Imported")
            self.assertEqual(int.from_bytes(frame[-4:], "little"), crc32(frame[:-4]))
            path = p / "frame.bin"
            path.write_bytes(frame)
            bad = bytearray(frame[:-4]); bad[4+4+7+32] = 1  # SSID padding
            bad += crc32(bad).to_bytes(4, "little")
            bad_path = p / "invalid.bin"
            bad_path.write_bytes(bad)
            # The same connection settings in an older V2 record with per-signal topics.
            v2 = b"HLC2" + frame[8:4+397] + b"".join(t.ljust(96, b"\0") for t in
                 (b"imported/hb", b"imported/pv", b"imported/grid", b"imported/house") + (b"",) * 6)
            self.assertEqual(len(v2), 1357)
            legacy = b"HIM1" + v2
            legacy += crc32(legacy).to_bytes(4, "little")
            legacy_path = p / "legacy.bin"
            legacy_path.write_bytes(legacy)
            subprocess.run([str(exe), str(path), str(bad_path), str(legacy_path)], check=True)

    def test_import_cli(self):
        from live_mqtt_provision import export_yaml
        from test_live_device_backup import GOOD
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp); src = p / "config.yaml"; dest = p / "import.bin"
            cmd = [sys.executable, str(Path(__file__).resolve().parents[3] / "tools/live_device_import.py"), str(src), str(dest)]
            src.write_text(export_yaml(GOOD))
            self.assertNotEqual(subprocess.run(cmd, capture_output=True).returncode, 0)
            self.assertFalse(dest.exists())
            src.write_text(export_yaml(GOOD, True))
            r = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertNotIn(GOOD["mqtt_pass"], r.stdout + r.stderr)
            self.assertEqual(dest.read_bytes(), encode_import(GOOD))
            self.assertNotEqual(subprocess.run(cmd, capture_output=True).returncode, 0)

    def test_explicit_usb_send(self):
        from unittest.mock import MagicMock, patch
        from live_device_import import send_import
        port = MagicMock()
        port.write.return_value = 5
        with patch.dict(sys.modules, {"serial": MagicMock(Serial=lambda **kwargs: port)}):
            send_import("COM4", b"frame")
            port.write.assert_called_once_with(b"frame")
            port.close.assert_called_once()
            self.assertFalse(port.dtr or port.rts)
            port.write.return_value = 2
            with self.assertRaises(OSError):
                send_import("COM4", b"frame")
            self.assertEqual(port.close.call_count, 2)
