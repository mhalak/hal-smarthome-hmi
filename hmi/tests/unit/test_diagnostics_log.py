"""Serial console performance line (HMI_PERF key=value)."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

DIAG = Path(__file__).resolve().parents[2] / "firmware/components/platform_services/diagnostics"


class DiagnosticsLogTests(unittest.TestCase):
    def test_log_line(self):
        source = r"""
#include "diagnostics_log.h"
#include <assert.h>
#include <string.h>

static int fields(const char *text)
{
    int n=0;
    for(const char *c=text;*c;c++)if(*c==' ')n++;
    return n;
}
int main(void)
{
    hmi_diag_snapshot_t snapshot = {0};
    char text[HMI_DIAG_LOG_LINE_CAP];
    /* Unmeasured values are "na", never a zero that looks like a reading. */
    assert(diagnostics_format_log_line(&snapshot,text,sizeof text));
    assert(!strncmp(text,"HMI_PERF up_s=na ",17));
    assert(strstr(text," fps=na ") && strstr(text," cpu=na ") && strstr(text," int_b=na"));
    assert(strstr(text," psram_b=na") && strstr(text," stack_min_b=na") && strstr(text," reset=na "));
    assert(strstr(text," acc=na") && strstr(text," rate=na") && strstr(text," age_ms=na"));
    assert(strstr(text," errs=0 drop=0") && !strchr(text,'\n'));
    hmi_diag_status_t *s=&snapshot.status;
    s->system=HMI_COMPONENT_READY;s->graphics=HMI_COMPONENT_READY;s->communication=HMI_COMPONENT_DEGRADED;
    s->transport=HMI_DIAG_MQTT;s->source=HMI_DIAG_SOURCE_NO_DATA;
    s->uptime_known=true;s->uptime_ms=125999;
    hmi_diag_perf_t *p=&s->perf;
    p->graphics_known=true;p->fps_x10=300;p->render_avg_us=8200;p->render_max_us=21000;
    p->render_worst_us=120000;p->slow_frames=2;p->frames_total=12345;
    p->memory_known=true;p->internal_free=120000;p->internal_min=90000;p->internal_largest=64000;p->largest_known=true;
    p->psram_known=true;p->psram_free=5000000;p->psram_min=4000000;p->psram_largest=3000000;
    p->cpu_known=true;p->cpu_load_pct[0]=34;p->cpu_load_pct[1]=12;p->busiest_pct=22;
    strcpy(p->busiest_task,"task lvgl=x:y");        /* characters that would split a token */
    p->stack_known=true;p->stack_min_free_bytes=412;strcpy(p->stack_min_task,"hmi_diag");p->task_count=17;
    p->reset_known=true;p->reset_reason=HMI_DIAG_RESET_TASK_WDT;p->status_period_max_ms=1003;
    p->rate_known=true;p->updates_per_s_x10=25;p->update_age_known=true;p->update_age_ms=0;
    s->comm_known=true;s->updates_accepted=7;s->updates_rejected=1;s->heartbeats=3;
    s->rtu_frames_ok=11;s->rtu_crc_errors=2;s->rtu_bad_frames=1;s->mqtt_messages=9;
    s->mqtt_bad_payload=4;s->mqtt_sessions=2;s->mqtt_dropped_disconnected=5;s->gmr_write_failures=6;
    snapshot.active_count=2;snapshot.dropped_reports=1;
    assert(diagnostics_format_log_line(&snapshot,text,sizeof text));
    assert(strstr(text,"HMI_PERF up_s=125 sys=ready gfx=ready comm=degraded transport=mqtt source=no_data"));
    assert(strstr(text," fps=30.0 frame_ms=8/21/120 slow=2 frames=12345"));
    assert(strstr(text," cpu=34/12 top=task_lvgl_x_y:22"));
    assert(strstr(text," int_b=120000/90000/64000 psram_b=5000000/4000000/3000000"));
    assert(strstr(text," stack_min_b=412@hmi_diag tasks=17"));
    assert(strstr(text," reset=task_wdt period_max_ms=1003"));
    assert(strstr(text," acc=7 rej=1 hb=3 rtu_ok=11 rtu_crc=2 rtu_bad=1 mqtt_msg=9 mqtt_bad=4 mqtt_sess=2 mqtt_drop=5 gmr_fail=6"));
    assert(strstr(text," rate=2.5 age_ms=0 errs=2 drop=1"));
    p->largest_known=false;
    assert(diagnostics_format_log_line(&snapshot,text,sizeof text));
    assert(strstr(text," int_b=120000/90000/na psram_b=5000000/4000000/na"));
    p->largest_known=true;
    p->internal_largest=0;
    assert(diagnostics_format_log_line(&snapshot,text,sizeof text));
    assert(strstr(text," int_b=120000/90000/0 "));
    /* Every value is a single "key=value" token. */
    for(const char *c=text+9;*c;c++)if(*c==' ')assert(c[1]>='a'&&c[1]<='z');
    assert(fields(text)>=20);
    /* Worst-case line still fits the documented capacity. */
    snapshot.status.uptime_ms=UINT64_MAX;
    p->fps_x10=UINT32_MAX;p->render_avg_us=UINT32_MAX;p->render_max_us=UINT32_MAX;p->render_worst_us=UINT32_MAX;
    p->slow_frames=UINT32_MAX;p->frames_total=UINT64_MAX;
    p->internal_free=p->internal_min=p->internal_largest=(size_t)-1;
    p->psram_free=p->psram_min=p->psram_largest=(size_t)-1;p->stack_min_free_bytes=(size_t)-1;
    memset(p->busiest_task,'b',HMI_DIAG_TASK_NAME_CAP-1);p->busiest_task[HMI_DIAG_TASK_NAME_CAP-1]=0;
    memset(p->stack_min_task,'s',HMI_DIAG_TASK_NAME_CAP-1);p->stack_min_task[HMI_DIAG_TASK_NAME_CAP-1]=0;
    p->task_count=UINT32_MAX;p->status_period_max_ms=UINT32_MAX;p->updates_per_s_x10=UINT32_MAX;p->update_age_ms=UINT64_MAX;
    s->updates_accepted=s->updates_rejected=s->heartbeats=s->rtu_frames_ok=s->rtu_crc_errors=UINT32_MAX;
    s->rtu_bad_frames=s->mqtt_messages=s->mqtt_bad_payload=s->mqtt_sessions=UINT32_MAX;
    s->mqtt_dropped_disconnected=s->gmr_write_failures=UINT32_MAX;
    snapshot.active_count=HMI_DIAG_MAX_ERRORS;snapshot.dropped_reports=UINT32_MAX;
    assert(diagnostics_format_log_line(&snapshot,text,sizeof text));
    /* Short buffers and invalid snapshots fail cleanly with an empty string. */
    char small[16];
    assert(!diagnostics_format_log_line(&snapshot,small,sizeof small)&&small[0]==0);
    snapshot.active_count=HMI_DIAG_MAX_ERRORS+1;
    assert(!diagnostics_format_log_line(&snapshot,text,sizeof text)&&text[0]==0);
    assert(!diagnostics_format_log_line(NULL,text,sizeof text)&&text[0]==0);
    assert(!diagnostics_format_log_line(&snapshot,NULL,sizeof text));
    assert(!diagnostics_format_log_line(&snapshot,text,0));
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            test = path / "test.c"
            test.write_text(source)
            exe = path / ("test.exe" if os.name == "nt" else "test")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(DIAG / "include"), str(test),
                str(DIAG / "diagnostics_log.c"), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

    def test_detail_line(self):
        source = r"""
#include "diagnostics_log.h"
#include <assert.h>
#include <string.h>

int main(void)
{
    hmi_diag_interval_detail_t d;
    char text[HMI_DIAG_DETAIL_LINE_CAP];
    memset(&d,0,sizeof d);
    /* Unmeasured: "na", never a zero that looks like a reading. */
    assert(diagnostics_format_detail_line(false,0,&d,text,sizeof text));
    assert(!strcmp(text,"HMI_PERF_DETAIL up_s=na ivl_n=na ivl_us=na ivl_over=na idle_gaps=na ihist=na ui=na "
        "render_us=na flush_us=na wait_us=na gmr_us=na hadd_us=na hview_us=na henc_us=na apply_us=na"));
    /* Known but empty window: explicit zeros and an empty histogram marker. */
    d.known=true;
    assert(diagnostics_format_detail_line(true,125999,&d,text,sizeof text));
    assert(!strcmp(text,"HMI_PERF_DETAIL up_s=125 ivl_n=0 ivl_us=0/0/0/0 ivl_over=0 idle_gaps=0 ihist=- ui=na "
        "render_us=na flush_us=na wait_us=na gmr_us=na hadd_us=na hview_us=na henc_us=na apply_us=na"));
    /* Sparse histogram: only non-empty bins, as bin:count, in ascending order. */
    d.samples=40;d.p50_us=26000;d.p95_us=51300;d.p99_us=51300;d.max_us=51300;d.idle_gaps=2;
    d.bins[25]=20;d.bins[51]=19;d.bins[HMI_DIAG_INTERVAL_BINS]=1;d.overflow=1;
    assert(diagnostics_format_detail_line(true,5000,&d,text,sizeof text));
    assert(!strcmp(text,"HMI_PERF_DETAIL up_s=5 ivl_n=40 ivl_us=26000/51300/51300/51300 ivl_over=1 idle_gaps=2 ihist=25:20,51:19,100:1 ui=na "
        "render_us=na flush_us=na wait_us=na gmr_us=na hadd_us=na hview_us=na henc_us=na apply_us=na"));
    assert(!strchr(text,'\n'));
    /* Work counters and spans: window deltas, "na" only for what was never observed. */
    d.ui_known=true;d.ui_cb=10;d.ui_draw=11;d.ui_phase=9;d.ui_rect=40;d.ui_area=123456;d.ui_full=1;d.ui_chart=2;d.ui_skip=77;
    d.span[HMI_DIAG_SPAN_RENDER]=(hmi_diag_span_t){true,10,8000,1200};
    d.span[HMI_DIAG_SPAN_FLUSH]=(hmi_diag_span_t){true,0,0,0};          /* observed earlier, idle now */
    d.span[HMI_DIAG_SPAN_GMR_READ]=(hmi_diag_span_t){true,1,300,300};
    d.span[HMI_DIAG_SPAN_APPLY]=(hmi_diag_span_t){true,1,900,900};
    assert(diagnostics_format_detail_line(true,5000,&d,text,sizeof text));
    assert(strstr(text," ihist=25:20,51:19,100:1 ui_cb=10 ui_draw=11 ui_phase=9 ui_rect=40 ui_area=123456 ui_full=1 ui_chart=2 ui_skip=77 "
        "render_us=8000/10/1200 flush_us=0/0/0 wait_us=na gmr_us=300/1/300 hadd_us=na hview_us=na henc_us=na apply_us=900/1/900"));
    /* Worst case (every bin, maximum counts) fits the documented capacity. */
    for(unsigned i=0;i<=HMI_DIAG_INTERVAL_BINS;i++)d.bins[i]=UINT32_MAX;
    d.samples=d.overflow=d.idle_gaps=d.p50_us=d.p95_us=d.p99_us=d.max_us=UINT32_MAX;
    d.ui_cb=d.ui_draw=d.ui_phase=d.ui_rect=d.ui_area=d.ui_full=d.ui_chart=d.ui_skip=UINT32_MAX;
    for(unsigned i=0;i<HMI_DIAG_SPAN_COUNT;i++)d.span[i]=(hmi_diag_span_t){true,UINT32_MAX,UINT32_MAX,UINT32_MAX};
    assert(diagnostics_format_detail_line(true,UINT64_MAX,&d,text,sizeof text));
    /* Short buffers and null arguments fail cleanly with an empty string. */
    char small[16];
    assert(!diagnostics_format_detail_line(true,0,&d,small,sizeof small)&&small[0]==0);
    assert(!diagnostics_format_detail_line(true,0,NULL,text,sizeof text)&&text[0]==0);
    assert(!diagnostics_format_detail_line(true,0,&d,NULL,sizeof text));
    assert(!diagnostics_format_detail_line(true,0,&d,text,0));
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            test = path / "test.c"
            test.write_text(source)
            exe = path / ("test.exe" if os.name == "nt" else "test")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(DIAG / "include"), str(test),
                str(DIAG / "diagnostics_log.c"), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
