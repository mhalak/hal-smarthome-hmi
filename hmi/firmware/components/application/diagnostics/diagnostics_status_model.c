#include "diagnostics_status_model.h"
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>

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
    if(!append(&out,&remaining,"\nTransport: %s   |   Source: %s\n",
        transport(s->transport),hmi_diag_source_health(s->source)))goto fail;
    if(s->comm_known){
        if(!append(&out,&remaining,
            "Accepted: %" PRIu32 "   Rejected: %" PRIu32 "   Heartbeats: %" PRIu32 "\n"
            "RTU CRC: %" PRIu32 "   MQTT payload: %" PRIu32 "   GMR writes failed: %" PRIu32 "\n",
            s->updates_accepted,s->updates_rejected,s->heartbeats,s->rtu_crc_errors,
            s->mqtt_bad_payload,s->gmr_write_failures))goto fail;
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
