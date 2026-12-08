"""Bounded thread-safe diagnostics error and status snapshots."""
from pathlib import Path
import os, shlex, subprocess, tempfile, unittest
DIAG=Path(__file__).resolve().parents[2]/"firmware/components/platform_services/diagnostics"

class DiagnosticsTests(unittest.TestCase):
    def test_connectivity_wiring(self):
        root=DIAG.parents[1]
        driver=(root/"communication/esp/comm_mqtt_driver.c").read_text()
        service=(root/"communication/esp/comm_service.c").read_text()
        manager=(root/"platform_services/system_manager/system_manager.c").read_text()
        gui=(root/"application/gui_framework/product_ui.c").read_text()
        header=(root/"application/gui_framework/hmi_view_header.c").read_text()
        self.assertIn("if (wifi_lost) s_wifi_ready = false",driver)
        self.assertIn("s_wifi_ready = true",driver)
        self.assertIn("IP_EVENT_STA_LOST_IP",driver)
        self.assertIn("session_lost(false)",driver)
        self.assertIn("out->wifi_ready = comm_mqtt_driver_wifi_ready()",service)
        self.assertIn("status.wifi_ready=counters.wifi_ready",manager)
        self.assertIn("status.mqtt_connected=counters.connected",manager)
        self.assertIn("diagnostics_connectivity(diagnostics_global()",gui)
        self.assertIn(".connectivity = &connectivity[page]",gui)
        self.assertIn("hmi_view_header_set_connectivity(&connectivity[i], wifi, mqtt)",gui)
        self.assertIn("LV_SYMBOL_WIFI",header)
        self.assertIn('" MQTT"',header)
        self.assertIn("hmi_view_header_set_connectivity(actions->connectivity, false, false)",header)
        self.assertIn("show_when(status->mqtt, wifi && mqtt)",header)

    def test_errors_and_status(self):
        source=r"""
#include "diagnostics_manager.h"
#include <cassert>
#include <cstring>
#include <thread>
#include <atomic>

int main()
{
    auto *d=diagnostics_create();assert(d);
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
    bool wifi=true,mqtt=true;
    assert(diagnostics_connectivity(d,&wifi,&mqtt)==HMI_DIAG_OK&&!wifi&&!mqtt);
    assert(diagnostics_connectivity(nullptr,&wifi,&mqtt)==HMI_DIAG_BAD_ARGUMENT);
    assert(diagnostics_connectivity(d,nullptr,&mqtt)==HMI_DIAG_BAD_ARGUMENT);
    assert(diagnostics_connectivity(d,&wifi,nullptr)==HMI_DIAG_BAD_ARGUMENT);
    // RTU and unknown status must not show network icons even with stray flags.
    status.wifi_ready=status.mqtt_connected=true;
    status.source=HMI_DIAG_SOURCE_ALIVE;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    assert(diagnostics_connectivity(d,&wifi,&mqtt)==HMI_DIAG_OK&&!wifi&&!mqtt);
    status.transport=HMI_DIAG_MQTT;status.comm_known=false;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    assert(diagnostics_connectivity(d,&wifi,&mqtt)==HMI_DIAG_OK&&!wifi&&!mqtt);
    status.comm_known=true;status.wifi_ready=false;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    assert(diagnostics_connectivity(d,&wifi,&mqtt)==HMI_DIAG_OK&&!wifi&&!mqtt);
    status.wifi_ready=true;status.mqtt_connected=false;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    assert(diagnostics_connectivity(d,&wifi,&mqtt)==HMI_DIAG_OK&&wifi&&!mqtt);
    status.mqtt_connected=true;status.source=HMI_DIAG_SOURCE_NO_DATA;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    assert(diagnostics_connectivity(d,&wifi,&mqtt)==HMI_DIAG_OK&&wifi&&!mqtt);
    status.source=HMI_DIAG_SOURCE_ALIVE;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    assert(diagnostics_connectivity(d,&wifi,&mqtt)==HMI_DIAG_OK&&wifi&&mqtt);
    status.source=HMI_DIAG_SOURCE_LOST;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    assert(diagnostics_connectivity(d,&wifi,&mqtt)==HMI_DIAG_OK&&wifi&&!mqtt);
    status.wifi_ready=false;
    assert(diagnostics_publish_status(d,&status)==HMI_DIAG_OK);
    assert(diagnostics_connectivity(d,&wifi,&mqtt)==HMI_DIAG_OK&&!wifi&&!mqtt);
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
