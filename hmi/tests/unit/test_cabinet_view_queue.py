"""A queued Cabinet wakeup must leave room for a simultaneous incoming MQTT event."""
from pathlib import Path
import os
import shlex
import subprocess as sp
import tempfile
import unittest


class CabinetViewQueue(unittest.TestCase):
    def test_live_burst(self):
        fw = Path(__file__).resolve().parents[2] / "firmware"
        sdk = {}
        for profile in ("sdkconfig.defaults", "sdkconfig.live.defaults"):
            for line in (fw / profile).read_text(encoding="utf-8").splitlines():
                if line.startswith("CONFIG_") and "=" in line:
                    key, value = line.split("=", 1)
                    sdk[key] = value
        custom = sdk.get("CONFIG_MQTT_USE_CUSTOM_CONFIG") == "y"
        slots = int(sdk.get("CONFIG_MQTT_EVENT_QUEUE_SIZE", "1")) if custom else 1
        self.assertEqual(sdk.get("CONFIG_HMI_LIVE_TELEMETRY_ONLY"), "y")
        driver = (fw / "components/communication/esp/comm_mqtt_driver.c").read_text(encoding="utf-8")
        i = driver.index("static void cabinet_view_tick(void)\n{")
        tick = driver[i:driver.index("\n}", i)+2]
        probe = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdatomic.h>
enum { CAB_VIEW_EVENT=0x4356, MQTT_USER_EVENT=4, ESP_OK=0 };
typedef struct { int client,event_id,msg_id; } esp_mqtt_event_t;
static int s_client=3, queued;
static atomic_bool s_broker_connected=true, view_ready=true, view_pending=false, view_sent=false;
static bool active;
static bool gmr_cabinet_active(void){return active;}
static int esp_mqtt_dispatch_custom_event(int client,esp_mqtt_event_t *e){
    assert(client==s_client && e->client==client);
    assert(e->event_id==MQTT_USER_EVENT && e->msg_id==CAB_VIEW_EVENT);
    if(queued==SLOTS)return -1;
    queued++;
    return ESP_OK;
}
""" + tick + r"""
int main(void){
    cabinet_view_tick();
    assert(!queued && !view_pending);
    active=true;
    for(int i=0;i<50;++i)cabinet_view_tick();
    assert(queued==1 && view_pending);
    if(queued>=SLOTS)return 7; /* An incoming packet needs a slot before this task drains the wakeup. */
    queued=SLOTS;
    view_pending=false;
    cabinet_view_tick();
    assert(queued==SLOTS && !view_pending);
    queued=0;
    cabinet_view_tick();
    assert(queued==1 && view_pending);
    active=false;
    view_pending=false;
    view_sent=true;
    queued=0;
    cabinet_view_tick();
    assert(queued==1 && view_pending);
    view_pending=view_sent=false;
    queued=0;
    for(int i=0;i<120;++i)cabinet_view_tick();
    assert(!queued && !view_pending);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as work:
            src, exe = Path(work)/"view.c", Path(work)/"view.exe"
            src.write_text(probe, encoding="utf-8")
            sp.run(shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c11", "-Wall", "-Wextra", "-Werror", "-UNDEBUG",
                f"-DSLOTS={slots}", str(src), "-o", str(exe)], check=True)
            self.assertEqual(sp.run([str(exe)]).returncode, 0,
                             f"Cabinet wakeup exhausted the {slots}-slot MQTT event queue")
