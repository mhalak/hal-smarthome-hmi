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
