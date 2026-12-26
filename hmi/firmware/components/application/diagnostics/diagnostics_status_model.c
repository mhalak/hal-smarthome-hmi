#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "diagnostics_status_model.h"
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

void hmi_diag_duration(uint64_t ms,char text[32])
{
    const uint64_t sec=ms/1000;
    if(sec>=3600)snprintf(text,32,"%" PRIu64 "h %02um",sec/3600,(unsigned)(sec/60%60));
    else if(sec>=60)snprintf(text,32,"%um %02us",(unsigned)(sec/60),(unsigned)(sec%60));
    else if(ms && !sec)snprintf(text,32,"<1s");
    else snprintf(text,32,"%us",(unsigned)sec);
}

/* Project the boot-relative observation onto the trusted clock. Never
 * invent a calendar time when SNTP was unavailable during an outage. */
static void link_time(const hmi_diag_status_t *now,uint64_t at,char text[28])
{
    if(now->utc_ms>0 && now->uptime_ms>=at && now->uptime_ms-at<(uint64_t)now->utc_ms){
        const time_t stamp=(time_t)(((uint64_t)now->utc_ms-(now->uptime_ms-at))/1000);
        struct tm utc;
#ifdef _WIN32
        if(gmtime_s(&utc,&stamp)==0)
#else
        if(gmtime_r(&stamp,&utc))
#endif
            if(strftime(text,28,"%m-%d %H:%M:%S",&utc))return;
    }
    const uint64_t sec=at/1000;
    snprintf(text,28,"+%02" PRIu64 ":%02u:%02u",sec/3600,(unsigned)(sec/60%60),(unsigned)(sec%60));
}

void hmi_diag_format_link(const hmi_diag_status_t *now,const hmi_diag_link_event_t *e,
                          hmi_diag_link_row_t *row)
{
    link_time(now,e->at_ms,row->time);
    row->layer=e->layer==HMI_LINK_WIFI?"Wi-Fi":e->layer==HMI_LINK_BROKER?"MQTT":"Source";
    row->note[0]=0;
    switch(e->kind){
    case HMI_LINK_UP:{
        row->state=e->layer==HMI_LINK_SOURCE?"Fresh":"Online";
        char ch[12]="",duration[32]="";
        if(e->layer==HMI_LINK_WIFI && e->detail)snprintf(ch,sizeof ch,"Ch %u  ",(unsigned)e->detail);
        if(e->duration_ms)hmi_diag_duration(e->duration_ms,duration);
        snprintf(row->note,sizeof row->note,"%s%s%s",ch,e->duration_ms?"After ":"",duration);
        break;
    }
    case HMI_LINK_DOWN:
    case HMI_LINK_RETRY:
        row->state=e->kind==HMI_LINK_RETRY?"Retrying":e->layer==HMI_LINK_SOURCE?"Stale":"Offline";
        if(e->layer==HMI_LINK_WIFI && e->detail){
            const char *why=e->detail==4?"Association lost":
                            e->detail==200?"Beacon timeout":e->detail==201?"No AP found":
                            e->detail==202?"Auth failed":e->detail==203?"Association failed":"Wi-Fi reason";
            snprintf(row->note,sizeof row->note,"%s (%u)",why,(unsigned)e->detail);
        }
        break;
    case HMI_LINK_RESTART:
        row->state="Recovery";
        snprintf(row->note,sizeof row->note,"Restarting Wi-Fi radio");
        break;
    default:row->state="Waiting";break;
    }
}

static const char *component(hmi_component_state_t state)
{
    switch(state){
    case HMI_COMPONENT_OFF:return "Off";
    case HMI_COMPONENT_STARTING:return "Starting";
    case HMI_COMPONENT_READY:return "Ready";
    case HMI_COMPONENT_DEGRADED:return "Degraded";
    case HMI_COMPONENT_FAILED:return "Failed";
    case HMI_COMPONENT_DISABLED:return "Disabled";
    default:return "Unknown";
    }
}
static const char *transport(hmi_diag_transport_t type)
{
    switch(type){
    case HMI_DIAG_RTU:return "RS485 / Modbus RTU";
    case HMI_DIAG_MQTT:return "MQTT";
    case HMI_DIAG_NO_TRANSPORT:return "None";
    default:return "Unknown";
    }
}
const char *hmi_diag_source_health(hmi_diag_link_state_t state)
{
    switch(state){
    case HMI_DIAG_SOURCE_NO_DATA:return "Waiting for data";
    case HMI_DIAG_SOURCE_ALIVE:return "Alive";
    case HMI_DIAG_SOURCE_LOST:return "Lost";
    default:return "Unknown";
    }
}
static const char *error_source(hmi_diag_source_t source)
{
    switch(source){
    case HMI_DIAG_SYSTEM:return "System";
    case HMI_DIAG_CONFIGURATION:return "Configuration";
    case HMI_DIAG_GRAPHICS:return "Graphics";
    case HMI_DIAG_COMMUNICATION:return "Communication";
    case HMI_DIAG_REGISTRY:return "Registry";
    default:return "Unknown";
    }
}
static const char *severity(hmi_diag_severity_t value)
{
    switch(value){
    case HMI_DIAG_INFO:return "Info";
    case HMI_DIAG_WARNING:return "Warning";
    case HMI_DIAG_ERROR:return "Error";
    case HMI_DIAG_CRITICAL:return "Critical";
    default:return "Unknown";
    }
}
static const char *description(uint32_t code)
{
    switch(code){
    case HMI_DIAG_ERR_BOOT:return "startup failed";
    case HMI_DIAG_ERR_SOURCE_LOST:return "source lost";
    case HMI_DIAG_ERR_DIRECTORY_LAYOUT:return "directory layout conflict";
    case HMI_DIAG_ERR_TASK:return "task unavailable";
    default:return "unrecognized error";
    }
}
static const char *reset_reason(hmi_diag_reset_t reason)
{
    switch(reason){
    case HMI_DIAG_RESET_POWER_ON:return "Power-on";
    case HMI_DIAG_RESET_SOFTWARE:return "Software restart";
    case HMI_DIAG_RESET_PANIC:return "Crash (panic)";
    case HMI_DIAG_RESET_INT_WDT:return "Interrupt watchdog";
    case HMI_DIAG_RESET_TASK_WDT:return "Task watchdog";
    case HMI_DIAG_RESET_OTHER_WDT:return "Other watchdog";
    case HMI_DIAG_RESET_BROWNOUT:return "Brownout";
    case HMI_DIAG_RESET_EXTERNAL:return "External reset";
    case HMI_DIAG_RESET_DEEP_SLEEP:return "Deep-sleep wake";
    case HMI_DIAG_RESET_OTHER:return "Other";
    default:return "Unknown";
    }
}
/* Microseconds as milliseconds with one decimal, rounded. */
static uint64_t ms_x10(uint32_t us){return ((uint64_t)us+50u)/100u;}
static bool append(char **out,size_t *remaining,const char *format,...)
{
    va_list args;
    va_start(args,format);
    int n=vsnprintf(*out,*remaining,format,args);
    va_end(args);
    if(n<0||(size_t)n>=*remaining)return false;
    *out+=n;
    *remaining-=(size_t)n;
    return true;
}

bool hmi_diag_format_status(const hmi_diag_snapshot_t *snapshot,char *text,size_t cap)
{
    if(!text||!cap)return false;
    text[0]=0;
    if(!snapshot||snapshot->active_count>HMI_DIAG_MAX_ERRORS)return false;
    const hmi_diag_status_t *s=&snapshot->status;
    char *out=text;
    size_t remaining=cap;
    if(!append(&out,&remaining,
        "System: %s   |   Version: %.*s\n"
        "Graphics: %s   |   Registry: %s\nConfiguration: %s   |   Communication: %s\n",
        component(s->system),HMI_DIAG_VERSION_CAP-1,s->version[0]?s->version:"unavailable",
        component(s->graphics),component(s->registry),component(s->configuration),
        component(s->communication)))goto fail;
    if(s->uptime_known){
        if(!append(&out,&remaining,"Uptime: %" PRIu64 " s\n",s->uptime_ms/1000))goto fail;
    }else if(!append(&out,&remaining,"Uptime: unavailable\n"))goto fail;
    if(s->heap_known){
        if(!append(&out,&remaining,"Heap: %zu B free / %zu B minimum\n",
            s->heap_free_bytes,s->heap_min_bytes))goto fail;
    }else if(!append(&out,&remaining,"Heap: unavailable\n"))goto fail;
    const hmi_diag_perf_t *p=&s->perf;
    if(!append(&out,&remaining,"\nPerformance\n"))goto fail;
    if(p->graphics_known){
        const uint64_t avg=ms_x10(p->render_avg_us),max=ms_x10(p->render_max_us),worst=ms_x10(p->render_worst_us);
        if(!append(&out,&remaining,
            "Display: %" PRIu32 ".%" PRIu32 " fps   |   refresh avg %" PRIu64 ".%" PRIu64
            " ms / max %" PRIu64 ".%" PRIu64 " ms\nWorst refresh: %" PRIu64 ".%" PRIu64
            " ms   |   Slow (>33 ms): %" PRIu32 "   |   Frames: %" PRIu64 "\n",
            p->fps_x10/10,p->fps_x10%10,avg/10,avg%10,max/10,max%10,worst/10,worst%10,
            p->slow_frames,p->frames_total))goto fail;
    }else if(!append(&out,&remaining,"Display: unavailable\n"))goto fail;
    if(p->cpu_known){
        if(!append(&out,&remaining,"CPU: core 0 %u%% / core 1 %u%%   |   Busiest task: %.*s %u%%\n",
            (unsigned)p->cpu_load_pct[0],(unsigned)p->cpu_load_pct[1],HMI_DIAG_TASK_NAME_CAP-1,
            p->busiest_task[0]?p->busiest_task:"none",(unsigned)p->busiest_pct))goto fail;
    }else if(!append(&out,&remaining,"CPU: unavailable\n"))goto fail;
    if(p->memory_known){
        if(!append(&out,&remaining,"Internal RAM: %zu B free / %zu B minimum",p->internal_free,p->internal_min))goto fail;
        if(p->largest_known&&!append(&out,&remaining," / %zu B largest block",p->internal_largest))goto fail;
        if(!append(&out,&remaining,"\n"))goto fail;
    }else if(!append(&out,&remaining,"Internal RAM: unavailable\n"))goto fail;
    if(p->psram_known){
        if(!append(&out,&remaining,"PSRAM: %zu B free / %zu B minimum",p->psram_free,p->psram_min))goto fail;
        if(p->largest_known&&!append(&out,&remaining," / %zu B largest block",p->psram_largest))goto fail;
        if(!append(&out,&remaining,"\n"))goto fail;
    }else if(!append(&out,&remaining,"PSRAM: unavailable\n"))goto fail;
    if(p->stack_known){
        if(!append(&out,&remaining,"Lowest stack: %zu B free (%.*s)   |   Tasks: %" PRIu32 "\n",
            p->stack_min_free_bytes,HMI_DIAG_TASK_NAME_CAP-1,p->stack_min_task,p->task_count))goto fail;
    }else if(!append(&out,&remaining,"Lowest stack: unavailable\n"))goto fail;
    if(!append(&out,&remaining,"Last reset: %s   |   Status period max: %" PRIu32 " ms\n",
        p->reset_known?reset_reason(p->reset_reason):"unavailable",p->status_period_max_ms))goto fail;
    if(p->rate_known){
        if(!append(&out,&remaining,"Updates: %" PRIu32 ".%" PRIu32 " / s",
            p->updates_per_s_x10/10,p->updates_per_s_x10%10))goto fail;
    }else if(!append(&out,&remaining,"Updates: unavailable"))goto fail;
    if(p->update_age_known){
        if(!append(&out,&remaining,"   |   Last update %" PRIu64 " ms ago\n",p->update_age_ms))goto fail;
    }else if(!append(&out,&remaining,"   |   Last update: never\n"))goto fail;
    if(!append(&out,&remaining,"\nTransport: %s   |   Source: %s\n",
        transport(s->transport),hmi_diag_source_health(s->source)))goto fail;
    if(s->comm_known){
        if(!append(&out,&remaining,
            "Accepted: %" PRIu32 "   Rejected: %" PRIu32 "   Heartbeats: %" PRIu32 "\n"
            "RTU CRC: %" PRIu32 "   MQTT payload: %" PRIu32 "   GMR writes failed: %" PRIu32 "\n",
            s->updates_accepted,s->updates_rejected,s->heartbeats,s->rtu_crc_errors,
            s->mqtt_bad_payload,s->gmr_write_failures))goto fail;
        if(!append(&out,&remaining,
            "RTU frames OK: %" PRIu32 "   bad: %" PRIu32 "   MQTT messages: %" PRIu32 "   sessions: %" PRIu32
            "   dropped offline: %" PRIu32 "\n",
            s->rtu_frames_ok,s->rtu_bad_frames,s->mqtt_messages,s->mqtt_sessions,
            s->mqtt_dropped_disconnected))goto fail;
    }else if(!append(&out,&remaining,"Counters: unavailable\n"))goto fail;
    if(!append(&out,&remaining,"\nActive errors: %zu   |   Dropped reports: %" PRIu32 "\n",
        snapshot->active_count,snapshot->dropped_reports))goto fail;
    for(size_t i=0;i<snapshot->active_count;i++){
        const hmi_diag_error_t *e=&snapshot->errors[i];
        if(!append(&out,&remaining,
            "\n%zu. %s / %" PRIu32 " / %s: %s\nOccurrences: %" PRIu32
            "   |   first %" PRIu64 " ms / last %" PRIu64 " ms\n",
            i+1,error_source(e->source),e->code,severity(e->severity),description(e->code),
            e->count,e->first_ms,e->last_ms))goto fail;
    }
    return true;
fail:
    text[0]=0;
    return false;
}

static bool append_stamp(char **out,size_t *remaining,hmi_dcore_stamp_t at)
{
    if(!append(out,remaining,"boot %" PRIu32 " +",at.boot_id))return false;
    return at.time_known?append(out,remaining,"%" PRIu64 " ms",at.time_ms):
                         append(out,remaining,"unknown");
}

bool hmi_diag_format_history(const hmi_dcore_dtc_t *rows,size_t count,bool storage,char *text,size_t cap)
{
    if(!text || !cap)return false;
    char *out=text;
    size_t remaining=cap;
    if((!rows && count) || count>HMI_DCORE_DTCS)goto fail;
    if(!append(&out,&remaining,"DTC history%s\n",storage?"":" (RAM only)"))goto fail;
    if(!count && !append(&out,&remaining,"No recorded faults"))goto fail;
    for(size_t i=0;i<count;i++){
        const hmi_dcore_dtc_t *d=&rows[i];
        if(!append(&out,&remaining,"%06" PRIX32 " %s x%" PRIu32 "   first ",d->id,
                   d->active?"active":"history",d->count) ||
           !append_stamp(&out,&remaining,d->first) || !append(&out,&remaining,"   last ") ||
           !append_stamp(&out,&remaining,d->last) || !append(&out,&remaining,"\n"))goto fail;
    }
    return true;
fail:
    text[0]=0;
    return false;
}
