"""Portable formatting for the Diagnostics System health panel."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2] / "firmware/components"
MODEL = ROOT / "application/diagnostics"
DIAG = ROOT / "platform_services/diagnostics/include"


class DiagnosticsStatusModelTests(unittest.TestCase):
    def test_unknown_live_and_full_error_list(self):
        source = r"""
#include "diagnostics_status_model.h"
#include <assert.h>
#include <string.h>

int main(void)
{
    hmi_diag_snapshot_t snapshot = {0};
    hmi_diag_link_row_t row;
    hmi_diag_link_event_t e={.layer=HMI_LINK_WIFI,.kind=HMI_LINK_DOWN,.detail=200,.at_ms=3723000};
    snapshot.status.uptime_ms=e.at_ms+10000;
    hmi_diag_format_link(&snapshot.status,&e,&row);
    assert(!strcmp(row.time,"+01:02:03") && !strcmp(row.layer,"Wi-Fi"));
    assert(strstr(row.note,"Beacon timeout") && strstr(row.note,"200"));
    snapshot.status.utc_ms=1704067210000LL;
    hmi_diag_format_link(&snapshot.status,&e,&row);
    assert(!strcmp(row.time,"01-01 00:00:00"));
    e.kind=HMI_LINK_RETRY;e.detail=201;
    hmi_diag_format_link(&snapshot.status,&e,&row);
    assert(strstr(row.note,"No AP found"));
    e.detail=4;
    hmi_diag_format_link(&snapshot.status,&e,&row);
    assert(strstr(row.note,"Association lost (4)"));
    e.kind=HMI_LINK_UP;e.detail=8;e.duration_ms=393000;
    hmi_diag_format_link(&snapshot.status,&e,&row);
    assert(strstr(row.note,"Ch 8") && strstr(row.note,"6m 33s"));
    e.kind=HMI_LINK_RESTART;
    hmi_diag_format_link(&snapshot.status,&e,&row);
    assert(strstr(row.note,"radio"));
    e.layer=HMI_LINK_BROKER;e.kind=HMI_LINK_UP;e.duration_ms=0;
    hmi_diag_format_link(&snapshot.status,&e,&row);
    assert(!strcmp(row.layer,"MQTT") && !*row.note);
    e.layer=HMI_LINK_SOURCE;e.kind=HMI_LINK_WAITING;
    hmi_diag_format_link(&snapshot.status,&e,&row);
    assert(!strcmp(row.layer,"Source") && !strcmp(row.state,"Waiting"));
    snapshot.status=(hmi_diag_status_t){0};
    char text[HMI_DIAG_TEXT_CAP];
    assert(hmi_diag_format_status(&snapshot,text,sizeof text));
    assert(strstr(text,"Version: unavailable") && strstr(text,"Uptime: unavailable"));
    assert(strstr(text,"Heap: unavailable") && strstr(text,"Counters: unavailable"));
    snapshot.status.system=HMI_COMPONENT_DEGRADED;
    snapshot.status.graphics=HMI_COMPONENT_READY;
    snapshot.status.registry=HMI_COMPONENT_READY;
    snapshot.status.configuration=HMI_COMPONENT_DISABLED;
    snapshot.status.communication=HMI_COMPONENT_DEGRADED;
    snapshot.status.transport=HMI_DIAG_RTU;
    snapshot.status.source=HMI_DIAG_SOURCE_LOST;
    snapshot.status.uptime_known=true;
    snapshot.status.uptime_ms=0;
    snapshot.status.heap_known=true;
    snapshot.status.heap_free_bytes=100;
    snapshot.status.heap_min_bytes=50;
    snapshot.status.comm_known=true;
    snapshot.status.updates_accepted=42;
    snapshot.status.rtu_crc_errors=7;
    strcpy(snapshot.status.version,"test-build");
    snapshot.active_count=HMI_DIAG_MAX_ERRORS;
    snapshot.dropped_reports=3;
    for(size_t i=0;i<snapshot.active_count;i++){
        snapshot.errors[i]=(hmi_diag_error_t){HMI_DIAG_COMMUNICATION,
            HMI_DIAG_ERR_SOURCE_LOST,HMI_DIAG_WARNING,2,100,200};
    }
    assert(hmi_diag_format_status(&snapshot,text,sizeof text));
    assert(strstr(text,"Version: test-build") && strstr(text,"Uptime: 0 s"));
    assert(strstr(text,"Heap: 100 B free / 50 B minimum"));
    assert(strstr(text,"Transport: RS485 / Modbus RTU"));
    assert(strstr(text,"Source: Lost"));
    assert(strstr(text,"Accepted: 42") && strstr(text,"RTU CRC: 7"));
    assert(strstr(text,"Active errors: 16") && strstr(text,"Dropped reports: 3"));
    assert(strstr(text,"Communication / 2 / Warning"));
    assert(strstr(text,"source lost") && strstr(text,"first 100 ms / last 200 ms"));
    assert(strstr(text,"16. Communication"));
    hmi_dcore_dtc_t rows[HMI_DCORE_DTCS]={0};
    rows[0].id=0x058002;rows[0].active=true;rows[0].count=3;
    rows[0].last.time_known=true;rows[0].last.boot_id=2;
    assert(hmi_diag_format_history(rows,HMI_DCORE_DTCS,false,text,sizeof text));
    assert(strstr(text,"RAM only") && strstr(text,"058002 active x3") && strstr(text,"history x0"));
    assert(strstr(text,"boot 2 +0 ms") && strstr(text,"unknown"));
    assert(!hmi_diag_format_history(rows,1,true,text,7) && !text[0]);
    assert(hmi_diag_format_history(rows,0,true,text,sizeof text) && strstr(text,"No recorded"));
    char short_text[8];
    assert(!hmi_diag_format_status(&snapshot,short_text,sizeof short_text));
    assert(short_text[0]==0);
    snapshot.active_count=HMI_DIAG_MAX_ERRORS+1;
    assert(!hmi_diag_format_status(&snapshot,text,sizeof text));
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            test = path / "test.c"
            test.write_text(source)
            exe = path / ("test.exe" if os.name == "nt" else "test")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(MODEL), "-I", str(DIAG), str(test),
                str(MODEL / "diagnostics_status_model.c"), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

    def test_performance_section(self):
        source = r"""
#include "diagnostics_status_model.h"
#include <assert.h>
#include <string.h>

int main(void)
{
    hmi_diag_snapshot_t snapshot = {0};
    char text[HMI_DIAG_TEXT_CAP];
    /* Nothing measured: every group says unavailable instead of showing zeros. */
    assert(hmi_diag_format_status(&snapshot,text,sizeof text));
    assert(strstr(text,"Performance"));
    assert(strstr(text,"Display: unavailable") && strstr(text,"CPU: unavailable"));
    assert(strstr(text,"Internal RAM: unavailable") && strstr(text,"PSRAM: unavailable"));
    assert(strstr(text,"Lowest stack: unavailable") && strstr(text,"Last reset: unavailable"));
    assert(strstr(text,"Updates: unavailable") && strstr(text,"Last update: never"));
    hmi_diag_perf_t *p = &snapshot.status.perf;
    p->graphics_known = true;
    p->fps_x10 = 301; p->render_avg_us = 8200; p->render_max_us = 21050; p->render_worst_us = 120000;
    p->slow_frames = 4; p->frames_total = 9876543210ULL;
    p->memory_known = true; p->internal_free = 120000; p->internal_min = 90000; p->internal_largest = 64000; p->largest_known = true;
    p->psram_known = true; p->psram_free = 5000000; p->psram_min = 4000000; p->psram_largest = 3000000;
    p->cpu_known = true; p->cpu_load_pct[0] = 34; p->cpu_load_pct[1] = 0; p->busiest_pct = 22;
    strcpy(p->busiest_task, "lvgl");
    p->stack_known = true; p->stack_min_free_bytes = 412; strcpy(p->stack_min_task, "hmi_diag"); p->task_count = 17;
    p->reset_known = true; p->reset_reason = HMI_DIAG_RESET_BROWNOUT; p->status_period_max_ms = 1003;
    p->rate_known = true; p->updates_per_s_x10 = 25; p->update_age_known = true; p->update_age_ms = 0;
    snapshot.status.comm_known = true;
    snapshot.status.rtu_frames_ok = 11; snapshot.status.mqtt_sessions = 2;
    assert(hmi_diag_format_status(&snapshot,text,sizeof text));
    assert(strstr(text,"Display: 30.1 fps") && strstr(text,"refresh avg 8.2 ms / max 21.1 ms"));
    assert(strstr(text,"Worst refresh: 120.0 ms") && strstr(text,"Slow (>33 ms): 4"));
    assert(strstr(text,"Frames: 9876543210"));
    assert(strstr(text,"CPU: core 0 34% / core 1 0%") && strstr(text,"Busiest task: lvgl 22%"));
    assert(strstr(text,"Internal RAM: 120000 B free / 90000 B minimum / 64000 B largest block"));
    assert(strstr(text,"PSRAM: 5000000 B free"));
    assert(strstr(text,"Lowest stack: 412 B free (hmi_diag)") && strstr(text,"Tasks: 17"));
    assert(strstr(text,"Last reset: Brownout") && strstr(text,"Status period max: 1003 ms"));
    assert(strstr(text,"Updates: 2.5 / s") && strstr(text,"Last update 0 ms ago"));
    assert(strstr(text,"RTU frames OK: 11") && strstr(text,"sessions: 2"));
    p->largest_known=false;
    assert(hmi_diag_format_status(&snapshot,text,sizeof text));
    assert(strstr(text,"120000 B free / 90000 B minimum") && !strstr(text,"largest block"));
    p->largest_known=true;
    /* Valid zero is shown as a measurement, and the busiest task may be absent. */
    p->fps_x10 = 0; p->render_avg_us = 0; p->render_max_us = 0; p->busiest_task[0] = 0; p->busiest_pct = 0;
    assert(hmi_diag_format_status(&snapshot,text,sizeof text));
    assert(strstr(text,"Display: 0.0 fps") && strstr(text,"Busiest task: none 0%"));
    /* The full error list still fits next to every metric. */
    snapshot.active_count = HMI_DIAG_MAX_ERRORS;
    for(size_t i=0;i<snapshot.active_count;i++){
        snapshot.errors[i]=(hmi_diag_error_t){HMI_DIAG_COMMUNICATION,
            HMI_DIAG_ERR_DIRECTORY_LAYOUT,HMI_DIAG_CRITICAL,UINT32_MAX,UINT64_MAX,UINT64_MAX};
    }
    snapshot.dropped_reports = UINT32_MAX;
    snapshot.status.updates_accepted = UINT32_MAX; snapshot.status.mqtt_dropped_disconnected = UINT32_MAX;
    assert(hmi_diag_format_status(&snapshot,text,sizeof text));
    assert(strstr(text,"16. Communication"));
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            test = path / "test.c"
            test.write_text(source)
            exe = path / ("test.exe" if os.name == "nt" else "test")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(MODEL), "-I", str(DIAG), str(test),
                str(MODEL / "diagnostics_status_model.c"), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
