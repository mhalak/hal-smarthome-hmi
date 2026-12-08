#include "diagnostics_manager.h"
#include <cstring>
#include <mutex>
#include <new>

struct hmi_diagnostics {
    std::mutex mutex;
    hmi_diag_snapshot_t value{};
};
namespace {
bool source_ok(hmi_diag_source_t source){return source>=HMI_DIAG_SYSTEM&&source<=HMI_DIAG_REGISTRY;}
bool state_ok(hmi_component_state_t state){return state>=HMI_COMPONENT_OFF&&state<=HMI_COMPONENT_DISABLED;}
void bump(uint32_t &n){if(n<UINT32_MAX)n++;}
}
extern "C" {
hmi_diagnostics_t *diagnostics_global(void){static hmi_diagnostics_t instance;return &instance;}
hmi_diagnostics_t *diagnostics_create(void){return new(std::nothrow) hmi_diagnostics;}
void diagnostics_destroy(hmi_diagnostics_t *d){delete d;}
hmi_diag_result_t diagnostics_report(hmi_diagnostics_t *d,hmi_diag_source_t source,
    uint32_t code,hmi_diag_severity_t severity,uint64_t now)
{
    if(!d||!source_ok(source)||!code||severity<HMI_DIAG_INFO||severity>HMI_DIAG_CRITICAL)
        return HMI_DIAG_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(d->mutex);
    auto &v=d->value;
    for(size_t i=0;i<v.active_count;i++){
        auto &e=v.errors[i];
        if(e.source!=source||e.code!=code)continue;
        if(now<e.last_ms)return HMI_DIAG_OUT_OF_ORDER;
        e.last_ms=now;e.severity=severity;bump(e.count);
        return HMI_DIAG_OK;
    }
    if(v.active_count==HMI_DIAG_MAX_ERRORS){bump(v.dropped_reports);return HMI_DIAG_CAPACITY;}
    v.errors[v.active_count++]={source,code,severity,1,now,now};
    return HMI_DIAG_OK;
}
hmi_diag_result_t diagnostics_clear(hmi_diagnostics_t *d,hmi_diag_source_t source,uint32_t code)
{
    if(!d||!source_ok(source)||!code)return HMI_DIAG_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(d->mutex);
    auto &v=d->value;
    for(size_t i=0;i<v.active_count;i++){
        if(v.errors[i].source!=source||v.errors[i].code!=code)continue;
        for(size_t j=i+1;j<v.active_count;j++)v.errors[j-1]=v.errors[j];
        v.errors[--v.active_count]={};
        return HMI_DIAG_OK;
    }
    return HMI_DIAG_NOT_FOUND;
}
hmi_diag_result_t diagnostics_query_active(hmi_diagnostics_t *d,hmi_diag_error_t *out,size_t cap,size_t *written)
{
    if(!d||!written||(cap&&!out))return HMI_DIAG_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(d->mutex);
    const auto &v=d->value;
    *written=v.active_count;
    if(cap<v.active_count)return HMI_DIAG_CAPACITY;
    for(size_t i=0;i<v.active_count;i++)out[i]=v.errors[i];
    return HMI_DIAG_OK;
}
hmi_diag_result_t diagnostics_publish_status(hmi_diagnostics_t *d,const hmi_diag_status_t *status)
{
    if(!d||!status||!state_ok(status->system)||!state_ok(status->graphics)||
       !state_ok(status->configuration)||!state_ok(status->communication)||!state_ok(status->registry)||
       status->transport<HMI_DIAG_NO_TRANSPORT||status->transport>HMI_DIAG_MQTT||
       status->source<HMI_DIAG_SOURCE_UNKNOWN||status->source>HMI_DIAG_SOURCE_LOST||
       (status->heap_known&&status->heap_min_bytes>status->heap_free_bytes)||
       !std::memchr(status->version,0,sizeof status->version))return HMI_DIAG_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(d->mutex);
    auto &old=d->value.status;
    if(old.uptime_known&&status->uptime_known&&status->uptime_ms<old.uptime_ms)return HMI_DIAG_OUT_OF_ORDER;
    old=*status;
    if(!old.uptime_known)old.uptime_ms=0;
    if(!old.heap_known)old.heap_free_bytes=old.heap_min_bytes=0;
    if(!old.comm_known){
        old.updates_accepted=old.updates_rejected=old.heartbeats=0;
        old.rtu_crc_errors=old.mqtt_bad_payload=old.gmr_write_failures=0;
        old.wifi_ready=old.mqtt_connected=false;
    }
    return HMI_DIAG_OK;
}
hmi_diag_result_t diagnostics_snapshot(hmi_diagnostics_t *d,hmi_diag_snapshot_t *out)
{
    if(!d||!out)return HMI_DIAG_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(d->mutex);
    *out=d->value;
    return HMI_DIAG_OK;
}
hmi_diag_result_t diagnostics_connectivity(hmi_diagnostics_t *d,bool *wifi,bool *mqtt)
{
    if(!d||!wifi||!mqtt)return HMI_DIAG_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(d->mutex);
    const auto &status=d->value.status;
    *wifi=status.comm_known&&status.transport==HMI_DIAG_MQTT&&status.wifi_ready;
    *mqtt=*wifi&&status.mqtt_connected&&status.source==HMI_DIAG_SOURCE_ALIVE;
    return HMI_DIAG_OK;
}
}
