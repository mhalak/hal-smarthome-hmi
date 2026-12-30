#include "diagnostics_manager.h"
#include <cstring>
#include <mutex>
#include <new>

struct hmi_diagnostics {
    std::mutex mutex;
    bool details_requested=false;
    hmi_diag_snapshot_t value{};
    struct Link {
        bool seen=false, up=false;
        uint64_t since=0,last_loss=0;
    } link[3];
    uint32_t restarts=0;
    uint8_t join_reason=0;
};
namespace {
/* The status producer runs even when Diagnostics is closed. Keep one bounded
 * journal under its existing mutex, without flash writes or GUI callbacks. */
void record(hmi_diag_links_t &log,hmi_diag_link_event_t e)
{
    unsigned i=0;
    while(i<log.count && log.events[i].at_ms>e.at_ms)++i;
    if(i==HMI_DIAG_LINK_CAP)return;
    if(log.count<HMI_DIAG_LINK_CAP)++log.count;
    for(unsigned j=log.count-1;j>i;--j)log.events[j]=log.events[j-1];
    log.events[i]=e;
}
void track_link(hmi_diagnostics &d,hmi_link_layer_t layer,bool up,uint64_t last_loss,
                uint8_t reason=0,uint8_t channel=0)
{
    auto &state=d.link[layer];
    auto &log=d.value.links;
    const uint64_t now=d.value.status.uptime_ms;
    if(!state.seen){
        state={true,up,now,last_loss};
        log.since_ms[layer]=now;
        record(log,{now,0,layer,up?HMI_LINK_UP:HMI_LINK_WAITING,channel});
        return;
    }
    /* A disconnect and reconnect can both fit inside one sampling period. */
    const bool lost=last_loss>state.last_loss && last_loss>=state.since && last_loss<=now;
    if(state.up && (!up || lost)){
        state.up=false;
        state.since=lost?last_loss:now;
        record(log,{state.since,0,layer,HMI_LINK_DOWN,reason});
    }
    if(last_loss<=now)state.last_loss=last_loss;
    if(!state.up && up){
        record(log,{now,now-state.since,layer,HMI_LINK_UP,channel});
        state.up=true;
        state.since=now;
    }
    log.since_ms[layer]=state.since;
}
void track_connections(hmi_diagnostics &d)
{
    const auto &s=d.value.status;
    if(!s.uptime_known || !s.comm_known)return;
    if(s.transport==HMI_DIAG_MQTT){
        track_link(d,HMI_LINK_WIFI,s.wifi_ready,s.wifi_loss_ms,s.wifi_reason,s.wifi_channel);
        track_link(d,HMI_LINK_BROKER,s.wifi_ready && s.mqtt_connected,s.mqtt_loss_ms);
        if(!s.wifi_ready && s.join_reason && s.join_reason!=d.join_reason)
            record(d.value.links,{s.uptime_ms,0,HMI_LINK_WIFI,HMI_LINK_RETRY,s.join_reason});
        d.join_reason=s.wifi_ready?0:s.join_reason;
        if(s.radio_restarts!=d.restarts){
            record(d.value.links,{s.uptime_ms,0,HMI_LINK_WIFI,HMI_LINK_RESTART,0});
            d.restarts=s.radio_restarts;
        }
    }
    if(s.transport!=HMI_DIAG_NO_TRANSPORT && s.source!=HMI_DIAG_SOURCE_UNKNOWN)
        track_link(d,HMI_LINK_SOURCE,s.source==HMI_DIAG_SOURCE_ALIVE,0);
}
bool source_ok(hmi_diag_source_t source){return source>=HMI_DIAG_SYSTEM&&source<=HMI_DIAG_REGISTRY;}
bool state_ok(hmi_component_state_t state){return state>=HMI_COMPONENT_OFF&&state<=HMI_COMPONENT_DISABLED;}
void bump(uint32_t &n){if(n<UINT32_MAX)n++;}
/* Only measurements that are internally impossible are refused; values are not
 * range-limited otherwise, because a debug metric must never be clipped. */
bool perf_ok(const hmi_diag_perf_t &p)
{
    if(p.reset_reason<HMI_DIAG_RESET_UNKNOWN||p.reset_reason>HMI_DIAG_RESET_OTHER)return false;
    if(!std::memchr(p.busiest_task,0,sizeof p.busiest_task)||
       !std::memchr(p.stack_min_task,0,sizeof p.stack_min_task))return false;
    if(p.graphics_known&&(p.render_avg_us>p.render_max_us||p.render_max_us>p.render_worst_us))return false;
    if(p.memory_known&&p.internal_min>p.internal_free)return false;
    if(p.psram_known&&p.psram_min>p.psram_free)return false;
    if(p.cpu_known){
        for(unsigned c=0;c<HMI_DIAG_CORES;c++)if(p.cpu_load_pct[c]>100)return false;
        if(p.busiest_pct>100)return false;
    }
    return true;
}
/* Clears every group that is not marked known, so stale or garbage values never surface. */
void scrub_perf(hmi_diag_perf_t &p,bool comm_known)
{
    hmi_diag_perf_t clean{};
    clean.largest_known=p.largest_known&&(p.memory_known||p.psram_known);
    if(p.graphics_known){clean.graphics_known=true;clean.fps_x10=p.fps_x10;clean.render_avg_us=p.render_avg_us;
        clean.render_max_us=p.render_max_us;clean.render_worst_us=p.render_worst_us;
        clean.slow_frames=p.slow_frames;clean.frames_total=p.frames_total;}
    if(p.memory_known){clean.memory_known=true;clean.internal_free=p.internal_free;
        clean.internal_min=p.internal_min;if(p.largest_known)clean.internal_largest=p.internal_largest;}
    if(p.psram_known){clean.psram_known=true;clean.psram_free=p.psram_free;
        clean.psram_min=p.psram_min;if(p.largest_known)clean.psram_largest=p.psram_largest;}
    if(p.cpu_known){clean.cpu_known=true;for(unsigned c=0;c<HMI_DIAG_CORES;c++)clean.cpu_load_pct[c]=p.cpu_load_pct[c];
        clean.busiest_pct=p.busiest_pct;std::memcpy(clean.busiest_task,p.busiest_task,sizeof clean.busiest_task);}
    if(p.stack_known){clean.stack_known=true;clean.stack_min_free_bytes=p.stack_min_free_bytes;
        std::memcpy(clean.stack_min_task,p.stack_min_task,sizeof clean.stack_min_task);clean.task_count=p.task_count;}
    if(p.reset_known){clean.reset_known=true;clean.reset_reason=p.reset_reason;}
    clean.status_period_max_ms=p.status_period_max_ms;
    if(comm_known&&p.rate_known){clean.rate_known=true;clean.updates_per_s_x10=p.updates_per_s_x10;}
    if(comm_known&&p.update_age_known){clean.update_age_known=true;clean.update_age_ms=p.update_age_ms;}
    p=clean;
}
}
extern "C" {
hmi_diagnostics_t *diagnostics_global(void){static hmi_diagnostics_t instance;return &instance;}
hmi_diagnostics_t *diagnostics_create(void){return new(std::nothrow) hmi_diagnostics;}
void diagnostics_destroy(hmi_diagnostics_t *d){delete d;}
void diagnostics_request_details(hmi_diagnostics_t *d,bool enabled)
{
    if(!d)return;
    std::lock_guard<std::mutex> lock(d->mutex);
    d->details_requested=enabled;
}
bool diagnostics_details_requested(hmi_diagnostics_t *d)
{
    if(!d)return false;
    std::lock_guard<std::mutex> lock(d->mutex);
    return d->details_requested;
}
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
       !std::memchr(status->version,0,sizeof status->version)||!perf_ok(status->perf))return HMI_DIAG_BAD_ARGUMENT;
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
        old.rtu_frames_ok=old.rtu_bad_frames=old.mqtt_messages=0;
        old.mqtt_sessions=old.mqtt_dropped_disconnected=0;
    }
    if(old.transport!=HMI_DIAG_MQTT||!old.wifi_ready||old.wifi_rssi>=0||old.wifi_rssi<=-128)
        old.wifi_rssi=0;
    scrub_perf(old.perf,old.comm_known);
    track_connections(*d);
    return HMI_DIAG_OK;
}
hmi_diag_result_t diagnostics_snapshot(hmi_diagnostics_t *d,hmi_diag_snapshot_t *out)
{
    if(!d||!out)return HMI_DIAG_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(d->mutex);
    *out=d->value;
    return HMI_DIAG_OK;
}
hmi_diag_result_t diagnostics_connectivity(hmi_diagnostics_t *d,hmi_diag_connectivity_t *out)
{
    if(!d||!out)return HMI_DIAG_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(d->mutex);
    const auto &status=d->value.status;
    out->enabled=status.comm_known&&status.transport==HMI_DIAG_MQTT;
    out->wifi=out->enabled&&status.wifi_ready;
    out->mqtt=out->wifi&&status.mqtt_connected;
    out->rssi=status.wifi_rssi;
    out->utc_ms=status.utc_ms;
    return HMI_DIAG_OK;
}
}
