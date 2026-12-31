"""Bounded thread-safe diagnostics error and status snapshots."""
from pathlib import Path
import os, shlex, subprocess, tempfile, unittest
DIAG=Path(__file__).resolve().parents[2]/"firmware/components/platform_services/diagnostics"

class DiagnosticsTests(unittest.TestCase):
    def test_link_history(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe=Path(tmp)/"links.exe"
            subprocess.run(shlex.split(os.environ.get("CXX","c++"))+[
                "-std=c++17","-Wall","-Wextra","-Werror","-pthread","-fno-exceptions","-fno-rtti",
                "-I",str(DIAG/"include"),str(Path(__file__).with_name("link_history.cpp")),
                str(DIAG/"diagnostics_manager.cpp"),"-o",str(exe)],check=True)
            subprocess.run([exe],check=True)

    def test_connectivity_wiring(self):
        root=DIAG.parents[1]
        driver=(root/"communication/esp/comm_mqtt_driver.c").read_text()
        service=(root/"communication/esp/comm_service.c").read_text()
        manager=(root/"platform_services/system_manager/system_manager.c").read_text()
        gui=(root/"application/gui_framework/product_ui.c").read_text()
        header=(root/"application/gui_framework/hmi_view_header.c").read_text()
        self.assertIn("s_wifi_ready = false",driver)
        self.assertIn("s_wifi_ready = true",driver)
        self.assertIn("IP_EVENT_STA_LOST_IP",driver)
        self.assertIn("session_lost(false, 0)",driver)
        self.assertIn("out->wifi_ready = comm_mqtt_driver_wifi_ready()",service)
        self.assertIn("esp_wifi_sta_get_rssi",driver)
        self.assertIn("comm_mqtt_driver_link_stats(out)",service)
        self.assertIn("out->wifi_rssi=s_wifi_ready?s_rssi:0",driver)
        self.assertIn("status.wifi_rssi=counters.wifi_rssi",manager)
        self.assertIn("status.wifi_ready=counters.wifi_ready",manager)
        self.assertIn("status.mqtt_connected=counters.transport==COMM_TRANSPORT_MQTT && counters.connected",manager)
        self.assertIn("diagnostics_connectivity(diagnostics_global()",gui)
        self.assertIn(".connectivity = &connectivity[page]",gui)
        self.assertIn("hmi_view_header_set_connectivity(&connectivity[i], level, link.mqtt)",gui)
        self.assertIn("hmi_wifi_level(level, link.enabled, link.wifi, link.rssi)",gui)
        self.assertIn("draw_wifi",header)
        self.assertNotIn("LV_SYMBOL_WIFI",header)
        self.assertNotIn("LV_SYMBOL_REFRESH",header)
        self.assertIn("&mqttBadge",header)
        self.assertIn("hmi_view_header_set_clock(&connectivity[i], link.utc_ms)",gui)
        self.assertIn("show_when(status->mqtt, mqtt)",header)

    def test_errors_and_status(self):
        source=r"""
#include "diagnostics_manager.h"
#include <cassert>
#include <cstring>
#include <thread>
#include <initializer_list>
#include <atomic>

int main()
{
    auto *d=diagnostics_create();assert(d);
    assert(!diagnostics_details_requested(d));
    diagnostics_request_details(d,true);
    assert(diagnostics_details_requested(d));
    diagnostics_request_details(d,false);
    assert(!diagnostics_details_requested(d));
    hmi_diag_snapshot_t s{};
    assert(diagnostics_snapshot(d,&s)==HMI_DIAG_OK&&s.active_count==0&&s.status.system==HMI_COMPONENT_OFF);
    assert(diagnostics_report(d,HMI_DIAG_CONFIGURATION,1,HMI_DIAG_WARNING,10)==HMI_DIAG_OK);
    assert(diagnostics_report(d,HMI_DIAG_CONFIGURATION,1,HMI_DIAG_ERROR,12)==HMI_DIAG_OK);
    assert(diagnostics_report(d,HMI_DIAG_CONFIGURATION,1,HMI_DIAG_ERROR,11)==HMI_DIAG_OUT_OF_ORDER);
    assert(diagnostics_snapshot(d,&s)==HMI_DIAG_OK&&s.active_count==1);
    assert(s.errors[0].count==2&&s.errors[0].first_ms==10&&s.errors[0].last_ms==12&&s.errors[0].severity==HMI_DIAG_ERROR);
    hmi_diag_error_t row{};
    size_t written=0;
    assert(diagnostics_query_active(d,&row,0,&written)==HMI_DIAG_CAPACITY&&written==1);
    assert(diagnostics_query_active(d,&row,1,&written)==HMI_DIAG_OK&&written==1&&row.code==1);
    assert(diagnostics_clear(d,HMI_DIAG_CONFIGURATION,1)==HMI_DIAG_OK);
    assert(diagnostics_clear(d,HMI_DIAG_CONFIGURATION,1)==HMI_DIAG_NOT_FOUND);
    for(unsigned i=1;i<=HMI_DIAG_MAX_ERRORS;i++)
        assert(diagnostics_report(d,HMI_DIAG_SYSTEM,i,HMI_DIAG_WARNING,20)==HMI_DIAG_OK);
    assert(diagnostics_report(d,HMI_DIAG_SYSTEM,99,HMI_DIAG_ERROR,21)==HMI_DIAG_CAPACITY);
    assert(diagnostics_snapshot(d,&s)==HMI_DIAG_OK&&s.active_count==HMI_DIAG_MAX_ERRORS&&s.dropped_reports==1);
    assert(diagnostics_clear(d,HMI_DIAG_SYSTEM,2)==HMI_DIAG_OK);
    assert(diagnostics_report(d,HMI_DIAG_SYSTEM,99,HMI_DIAG_ERROR,22)==HMI_DIAG_OK);
    hmi_diag_status_t status{};
    status.system=HMI_COMPONENT_READY;status.graphics=HMI_COMPONENT_READY;
    status.communication=HMI_COMPONENT_DEGRADED;status.transport=HMI_DIAG_RTU;
    status.source=HMI_DIAG_SOURCE_LOST;
    status.uptime_known=true;status.uptime_ms=1000;
    status.heap_known=true;status.heap_free_bytes=100;status.heap_min_bytes=50;
    status.comm_known=true;status.updates_accepted=5;
    std::strcpy(status.version,"test");
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    assert(diagnostics_snapshot(d,&s)==HMI_DIAG_OK&&s.status.heap_free_bytes==100&&!std::strcmp(s.status.version,"test"));
    hmi_diag_connectivity_t link{};
    auto read_link=[&](){assert(diagnostics_connectivity(d,&link)==HMI_DIAG_OK);};
    read_link();assert(!link.enabled&&!link.wifi&&!link.mqtt&&!link.rssi);
    assert(link.utc_ms==0);
    status.utc_ms=1798585200000LL;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    read_link();assert(!link.mqtt && link.utc_ms==status.utc_ms);
    assert(diagnostics_connectivity(nullptr,&link)==HMI_DIAG_BAD_ARGUMENT);
    assert(diagnostics_connectivity(d,nullptr)==HMI_DIAG_BAD_ARGUMENT);
    // RTU and unknown status must not show network icons even with stray flags.
    status.wifi_ready=status.mqtt_connected=true;
    status.source=HMI_DIAG_SOURCE_ALIVE;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    read_link();assert(!link.enabled&&!link.wifi&&!link.mqtt&&!link.rssi);
    status.transport=HMI_DIAG_MQTT;status.comm_known=false;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    read_link();assert(!link.enabled&&!link.wifi&&!link.mqtt&&!link.rssi);
    status.comm_known=true;status.wifi_ready=false;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    read_link();assert(link.enabled&&!link.wifi&&!link.mqtt&&!link.rssi);
    status.wifi_ready=true;status.mqtt_connected=false;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    read_link();assert(link.enabled&&link.wifi&&!link.mqtt);
    assert(link.rssi==0);
    status.wifi_rssi=-71;
    status.mqtt_connected=true;status.source=HMI_DIAG_SOURCE_NO_DATA;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    read_link();assert(link.enabled&&link.wifi&&link.mqtt);
    status.source=HMI_DIAG_SOURCE_ALIVE;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    read_link();assert(link.wifi&&link.mqtt&&link.rssi==-71);
    status.source=HMI_DIAG_SOURCE_LOST;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    read_link();assert(link.enabled&&link.wifi&&link.mqtt);
    assert(link.rssi==-71); // stale MQTT data does not invalidate Wi-Fi
    for(int bad : {0, 1, -128, -1000}){
        status.wifi_rssi=bad;
        assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
        read_link();assert(link.wifi&&!link.rssi);
    }
    status.wifi_rssi=-71;
    status.wifi_ready=false;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    read_link();assert(link.enabled&&!link.wifi&&!link.mqtt&&!link.rssi);
    auto invalid=status;invalid.heap_min_bytes=101;
    assert(diagnostics_publish_status(d,&invalid)==HMI_DIAG_BAD_ARGUMENT);
    invalid=status;invalid.uptime_ms=999;
    assert(diagnostics_publish_status(d,&invalid)==HMI_DIAG_OUT_OF_ORDER);
    assert(diagnostics_snapshot(d,&s)==HMI_DIAG_OK&&s.status.uptime_ms==1000);
    std::atomic<bool> done{false};
    std::thread writer([&]{
        for(uint64_t i=1001;i<2000;i++){
            status.uptime_ms=i;status.heap_free_bytes=(size_t)i;status.heap_min_bytes=(size_t)i;
            assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
        }
        done=true;
    });
    do{
        assert(diagnostics_snapshot(d,&s)==HMI_DIAG_OK);
        if(s.status.uptime_ms>1000)assert(s.status.heap_free_bytes==s.status.uptime_ms&&s.status.heap_min_bytes==s.status.uptime_ms);
    }while(!done);
    writer.join();diagnostics_destroy(d);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"test.cpp";exe=p/("test.exe" if os.name=="nt" else "test")
            src.write_text(source,encoding="utf-8")
            cxx=shlex.split(os.environ.get("CXX","c++"))
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread","-fno-exceptions","-fno-rtti",
                "-I",str(DIAG/"include"),str(src),str(DIAG/"diagnostics_manager.cpp"),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)

    def test_performance_metrics(self):
        source=r"""
#include "diagnostics_manager.h"
#include <cassert>
#include <cstring>

static hmi_diag_status_t base()
{
    hmi_diag_status_t s{};
    s.system=s.graphics=HMI_COMPONENT_READY;
    s.uptime_known=true;s.uptime_ms=10;
    std::strcpy(s.version,"t");
    return s;
}
int main()
{
    auto *d=diagnostics_create();assert(d);
    hmi_diag_snapshot_t snap{};
    /* Known groups are stored, unknown groups are zeroed even when garbage was supplied. */
    auto s=base();
    s.perf.graphics_known=true;s.perf.fps_x10=301;s.perf.render_avg_us=8000;
    s.perf.render_max_us=21000;s.perf.render_worst_us=120000;s.perf.slow_frames=4;s.perf.frames_total=999;
    s.perf.memory_known=true;s.perf.internal_free=1000;s.perf.internal_min=800;s.perf.internal_largest=500;s.perf.largest_known=true;
    s.perf.psram_known=false;s.perf.psram_free=77;s.perf.psram_min=7;
    s.perf.cpu_known=false;s.perf.cpu_load_pct[0]=250;s.perf.busiest_pct=250;
    s.perf.stack_known=true;s.perf.stack_min_free_bytes=412;s.perf.task_count=17;
    std::strcpy(s.perf.stack_min_task,"lvgl");
    s.perf.reset_known=false;s.perf.reset_reason=HMI_DIAG_RESET_BROWNOUT;
    s.perf.rate_known=true;s.perf.updates_per_s_x10=20;
    s.perf.update_age_known=true;s.perf.update_age_ms=900;
    s.comm_known=false;s.rtu_frames_ok=5;s.mqtt_sessions=2;
    s.perf.status_period_max_ms=1003;
    assert(diagnostics_publish_status(d,&s)==HMI_DIAG_OK);
    assert(diagnostics_snapshot(d,&snap)==HMI_DIAG_OK);
    const auto &p=snap.status.perf;
    assert(p.graphics_known&&p.fps_x10==301&&p.render_avg_us==8000&&p.render_max_us==21000);
    assert(p.render_worst_us==120000&&p.slow_frames==4&&p.frames_total==999);
    assert(p.memory_known&&p.internal_free==1000&&p.internal_min==800&&p.internal_largest==500);
    assert(!p.psram_known&&p.psram_free==0&&p.psram_min==0);
    assert(!p.cpu_known&&p.cpu_load_pct[0]==0&&p.busiest_pct==0);
    assert(p.stack_known&&p.stack_min_free_bytes==412&&p.task_count==17&&!std::strcmp(p.stack_min_task,"lvgl"));
    assert(!p.reset_known&&p.reset_reason==HMI_DIAG_RESET_UNKNOWN);
    assert(p.status_period_max_ms==1003);
    /* Rate and update age belong to the communication group. */
    assert(!p.rate_known&&p.updates_per_s_x10==0&&!p.update_age_known&&p.update_age_ms==0);
    assert(snap.status.rtu_frames_ok==0&&snap.status.mqtt_sessions==0);
    /* Disabling details must clear the previous largest block, even with a nonzero input. */
    s.perf.largest_known=false;
    assert(diagnostics_publish_status(d,&s)==HMI_DIAG_OK);
    assert(diagnostics_snapshot(d,&snap)==HMI_DIAG_OK);
    assert(!p.largest_known&&p.internal_largest==0&&p.internal_free==1000);
    /* With communication known they pass through. */
    s.comm_known=true;s.uptime_ms=11;
    assert(diagnostics_publish_status(d,&s)==HMI_DIAG_OK);
    assert(diagnostics_snapshot(d,&snap)==HMI_DIAG_OK);
    assert(snap.status.perf.rate_known&&snap.status.perf.updates_per_s_x10==20);
    assert(snap.status.perf.update_age_known&&snap.status.perf.update_age_ms==900);
    assert(snap.status.rtu_frames_ok==5&&snap.status.mqtt_sessions==2);
    /* Zero is a valid measurement when the group is known. */
    s=base();s.uptime_ms=12;
    s.perf.graphics_known=true;s.perf.memory_known=true;s.perf.cpu_known=true;
    s.perf.psram_known=true;
    assert(diagnostics_publish_status(d,&s)==HMI_DIAG_OK);
    assert(diagnostics_snapshot(d,&snap)==HMI_DIAG_OK);
    assert(snap.status.perf.graphics_known&&snap.status.perf.fps_x10==0&&snap.status.perf.cpu_known);
    assert(snap.status.perf.psram_known&&snap.status.perf.internal_free==0);
    /* Impossible combinations are refused and leave the previous snapshot untouched. */
    auto bad=base();bad.uptime_ms=13;
    bad.perf.graphics_known=true;bad.perf.render_avg_us=10;bad.perf.render_max_us=5;bad.perf.render_worst_us=5;
    assert(diagnostics_publish_status(d,&bad)==HMI_DIAG_BAD_ARGUMENT);
    bad=base();bad.uptime_ms=13;bad.perf.graphics_known=true;bad.perf.render_max_us=9;bad.perf.render_worst_us=8;
    assert(diagnostics_publish_status(d,&bad)==HMI_DIAG_BAD_ARGUMENT);
    bad=base();bad.uptime_ms=13;bad.perf.memory_known=true;bad.perf.internal_free=1;bad.perf.internal_min=2;
    assert(diagnostics_publish_status(d,&bad)==HMI_DIAG_BAD_ARGUMENT);
    bad=base();bad.uptime_ms=13;bad.perf.psram_known=true;bad.perf.psram_free=1;bad.perf.psram_min=2;
    assert(diagnostics_publish_status(d,&bad)==HMI_DIAG_BAD_ARGUMENT);
    bad=base();bad.uptime_ms=13;bad.perf.cpu_known=true;bad.perf.cpu_load_pct[1]=101;
    assert(diagnostics_publish_status(d,&bad)==HMI_DIAG_BAD_ARGUMENT);
    bad=base();bad.uptime_ms=13;bad.perf.cpu_known=true;bad.perf.busiest_pct=101;
    assert(diagnostics_publish_status(d,&bad)==HMI_DIAG_BAD_ARGUMENT);
    bad=base();bad.uptime_ms=13;bad.perf.reset_known=true;bad.perf.reset_reason=(hmi_diag_reset_t)12;
    assert(diagnostics_publish_status(d,&bad)==HMI_DIAG_BAD_ARGUMENT);
    bad=base();bad.uptime_ms=13;std::memset(bad.perf.busiest_task,'x',sizeof bad.perf.busiest_task);
    assert(diagnostics_publish_status(d,&bad)==HMI_DIAG_BAD_ARGUMENT);
    assert(diagnostics_snapshot(d,&snap)==HMI_DIAG_OK&&snap.status.uptime_ms==12);
    diagnostics_destroy(d);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"test.cpp";exe=p/("test.exe" if os.name=="nt" else "test")
            src.write_text(source,encoding="utf-8")
            cxx=shlex.split(os.environ.get("CXX","c++"))
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread","-fno-exceptions","-fno-rtti",
                "-I",str(DIAG/"include"),str(src),str(DIAG/"diagnostics_manager.cpp"),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
