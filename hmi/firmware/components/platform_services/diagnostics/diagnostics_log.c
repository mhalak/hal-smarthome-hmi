#include "diagnostics_log.h"
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>

static const char *state_token(hmi_component_state_t state)
{
    switch(state){
    case HMI_COMPONENT_OFF:return "off";
    case HMI_COMPONENT_STARTING:return "starting";
    case HMI_COMPONENT_READY:return "ready";
    case HMI_COMPONENT_DEGRADED:return "degraded";
    case HMI_COMPONENT_FAILED:return "failed";
    case HMI_COMPONENT_DISABLED:return "disabled";
    default:return "unknown";
    }
}
static const char *source_token(hmi_diag_link_state_t state)
{
    switch(state){
    case HMI_DIAG_SOURCE_NO_DATA:return "no_data";
    case HMI_DIAG_SOURCE_ALIVE:return "alive";
    case HMI_DIAG_SOURCE_LOST:return "lost";
    default:return "unknown";
    }
}
static const char *transport_token(hmi_diag_transport_t type)
{
    switch(type){
    case HMI_DIAG_RTU:return "rtu";
    case HMI_DIAG_MQTT:return "mqtt";
    case HMI_DIAG_NO_TRANSPORT:return "none";
    default:return "unknown";
    }
}
static const char *reset_token(hmi_diag_reset_t reason)
{
    switch(reason){
    case HMI_DIAG_RESET_POWER_ON:return "power_on";
    case HMI_DIAG_RESET_SOFTWARE:return "software";
    case HMI_DIAG_RESET_PANIC:return "panic";
    case HMI_DIAG_RESET_INT_WDT:return "int_wdt";
    case HMI_DIAG_RESET_TASK_WDT:return "task_wdt";
    case HMI_DIAG_RESET_OTHER_WDT:return "other_wdt";
    case HMI_DIAG_RESET_BROWNOUT:return "brownout";
    case HMI_DIAG_RESET_EXTERNAL:return "external";
    case HMI_DIAG_RESET_DEEP_SLEEP:return "deep_sleep";
    case HMI_DIAG_RESET_OTHER:return "other";
    default:return "unknown";
    }
}
static bool append(char **out,size_t *remaining,const char *format,...)
{
    va_list args;
    va_start(args,format);
    const int n=vsnprintf(*out,*remaining,format,args);
    va_end(args);
    if(n<0||(size_t)n>=*remaining)return false;
    *out+=n;
    *remaining-=(size_t)n;
    return true;
}
/* Task names are copied into a log token: anything that could split it becomes '_'. */
static void token(char *to,const char *from)
{
    size_t n=0;
    while(n<HMI_DIAG_TASK_NAME_CAP-1&&from[n]){
        const char c=from[n];
        to[n]=(c<=' '||c==':'||c=='='||c>'~')?'_':c;
        n++;
    }
    to[n]=0;
}
bool diagnostics_format_log_line(const hmi_diag_snapshot_t *snapshot,char *text,size_t cap)
{
    if(!text||!cap)return false;
    text[0]=0;
    if(!snapshot||snapshot->active_count>HMI_DIAG_MAX_ERRORS)return false;
    const hmi_diag_status_t *s=&snapshot->status;
    const hmi_diag_perf_t *p=&s->perf;
    char *out=text;
    size_t left=cap;
    if(!append(&out,&left,"HMI_PERF"))goto fail;
    if(s->uptime_known){if(!append(&out,&left," up_s=%" PRIu64,s->uptime_ms/1000))goto fail;}
    else if(!append(&out,&left," up_s=na"))goto fail;
    if(!append(&out,&left," sys=%s gfx=%s comm=%s transport=%s source=%s",state_token(s->system),
        state_token(s->graphics),state_token(s->communication),transport_token(s->transport),
        source_token(s->source)))goto fail;
    if(p->graphics_known){
        if(!append(&out,&left," fps=%" PRIu32 ".%" PRIu32 " frame_ms=%" PRIu32 "/%" PRIu32 "/%" PRIu32
            " slow=%" PRIu32 " frames=%" PRIu64,p->fps_x10/10,p->fps_x10%10,
            p->render_avg_us/1000,p->render_max_us/1000,p->render_worst_us/1000,
            p->slow_frames,p->frames_total))goto fail;
    }else if(!append(&out,&left," fps=na frame_ms=na slow=na frames=na"))goto fail;
    if(p->cpu_known){
        char name[HMI_DIAG_TASK_NAME_CAP];
        token(name,p->busiest_task);
        if(!append(&out,&left," cpu=%u/%u top=%s:%u",(unsigned)p->cpu_load_pct[0],
            (unsigned)p->cpu_load_pct[1],name[0]?name:"-",(unsigned)p->busiest_pct))goto fail;
    }else if(!append(&out,&left," cpu=na top=na"))goto fail;
    if(p->memory_known){
        if(!append(&out,&left," int_b=%zu/%zu/",p->internal_free,p->internal_min))goto fail;
        if(!append(&out,&left,p->largest_known?"%zu":"na",p->internal_largest))goto fail;
    }else if(!append(&out,&left," int_b=na"))goto fail;
    if(p->psram_known){
        if(!append(&out,&left," psram_b=%zu/%zu/",p->psram_free,p->psram_min))goto fail;
        if(!append(&out,&left,p->largest_known?"%zu":"na",p->psram_largest))goto fail;
    }else if(!append(&out,&left," psram_b=na"))goto fail;
    if(p->stack_known){
        char name[HMI_DIAG_TASK_NAME_CAP];
        token(name,p->stack_min_task);
        if(!append(&out,&left," stack_min_b=%zu@%s tasks=%" PRIu32,p->stack_min_free_bytes,
            name[0]?name:"-",p->task_count))goto fail;
    }else if(!append(&out,&left," stack_min_b=na tasks=na"))goto fail;
    if(!append(&out,&left," reset=%s period_max_ms=%" PRIu32,
        p->reset_known?reset_token(p->reset_reason):"na",p->status_period_max_ms))goto fail;
    if(s->comm_known){
        if(!append(&out,&left," acc=%" PRIu32 " rej=%" PRIu32 " hb=%" PRIu32 " rtu_ok=%" PRIu32
            " rtu_crc=%" PRIu32 " rtu_bad=%" PRIu32 " mqtt_msg=%" PRIu32 " mqtt_bad=%" PRIu32
            " mqtt_sess=%" PRIu32 " mqtt_drop=%" PRIu32 " gmr_fail=%" PRIu32,
            s->updates_accepted,s->updates_rejected,s->heartbeats,s->rtu_frames_ok,s->rtu_crc_errors,
            s->rtu_bad_frames,s->mqtt_messages,s->mqtt_bad_payload,s->mqtt_sessions,
            s->mqtt_dropped_disconnected,s->gmr_write_failures))goto fail;
    }else if(!append(&out,&left," acc=na"))goto fail;
    if(p->rate_known){
        if(!append(&out,&left," rate=%" PRIu32 ".%" PRIu32,p->updates_per_s_x10/10,p->updates_per_s_x10%10))goto fail;
    }else if(!append(&out,&left," rate=na"))goto fail;
    if(p->update_age_known){
        if(!append(&out,&left," age_ms=%" PRIu64,p->update_age_ms))goto fail;
    }else if(!append(&out,&left," age_ms=na"))goto fail;
    if(!append(&out,&left," errs=%zu drop=%" PRIu32,snapshot->active_count,snapshot->dropped_reports))goto fail;
    return true;
fail:
    text[0]=0;
    return false;
}
bool diagnostics_format_detail_line(bool uptime_known,uint64_t uptime_ms,const hmi_diag_interval_detail_t *detail,
    char *text,size_t cap)
{
    static const char *const span_names[HMI_DIAG_SPAN_COUNT]={"render_us","flush_us","wait_us","gmr_us",
        "hadd_us","hview_us","henc_us","apply_us"};
    if(!text||!cap)return false;
    text[0]=0;
    if(!detail)return false;
    char *out=text;
    size_t left=cap;
    if(!append(&out,&left,"HMI_PERF_DETAIL"))goto fail;
    if(uptime_known){if(!append(&out,&left," up_s=%" PRIu64,uptime_ms/1000))goto fail;}
    else if(!append(&out,&left," up_s=na"))goto fail;
    if(!detail->known){
        if(!append(&out,&left," ivl_n=na ivl_us=na ivl_over=na idle_gaps=na ihist=na"))goto fail;
    }else{
        if(!append(&out,&left," ivl_n=%" PRIu32 " ivl_us=%" PRIu32 "/%" PRIu32 "/%" PRIu32 "/%" PRIu32
            " ivl_over=%" PRIu32 " idle_gaps=%" PRIu32 " ihist=",detail->samples,detail->p50_us,detail->p95_us,
            detail->p99_us,detail->max_us,detail->overflow,detail->idle_gaps))goto fail;
        bool any=false;
        for(unsigned i=0;i<=HMI_DIAG_INTERVAL_BINS;i++){
            if(!detail->bins[i])continue;
            if(!append(&out,&left,"%s%u:%" PRIu32,any?",":"",i,detail->bins[i]))goto fail;
            any=true;
        }
        if(!any&&!append(&out,&left,"-"))goto fail;
    }
    if(detail->ui_known){
        if(!append(&out,&left," ui_cb=%" PRIu32 " ui_draw=%" PRIu32 " ui_phase=%" PRIu32 " ui_rect=%" PRIu32
            " ui_area=%" PRIu32 " ui_full=%" PRIu32 " ui_chart=%" PRIu32 " ui_skip=%" PRIu32,detail->ui_cb,
            detail->ui_draw,detail->ui_phase,detail->ui_rect,detail->ui_area,detail->ui_full,detail->ui_chart,
            detail->ui_skip))goto fail;
    }else if(!append(&out,&left," ui=na"))goto fail;
    for(unsigned i=0;i<HMI_DIAG_SPAN_COUNT;i++){
        const hmi_diag_span_t *s=&detail->span[i];
        if(s->known){
            if(!append(&out,&left," %s=%" PRIu32 "/%" PRIu32 "/%" PRIu32,span_names[i],s->sum_us,s->count,s->max_us))goto fail;
        }else if(!append(&out,&left," %s=na",span_names[i]))goto fail;
    }
    return true;
fail:
    text[0]=0;
    return false;
}
