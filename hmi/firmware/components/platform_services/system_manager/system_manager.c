#include <inttypes.h>
#include "system_manager.h"
#include "product_ui.h"

#include "comm_service.h"
#include "communication_gmr.h"
#include "gmr_data.h"
#include "gmr_cabinet.h"
#include "esp_random.h"
#include "hmi_time_port.h"
#include "hmi_storage_port.h"
#include "diagnostic_history.h"
#include "sdkconfig.h"
#if CONFIG_HMI_MAIN_VALVE_CONTROL
#include "comm_actions.h"
#include "gmr_water.h"
#endif
#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE)
#include "hmi_live_config.h"
#include "hmi_live_editor.h"
#include "hmi_usb_import.h"
/* Keep the boot record (secrets included) off the main task's stack. */
static hmi_live_config_t live_config;
static hmi_live_link_t live_link;

static hmi_live_test_result_t test_live_connection(hmi_live_test_t connection)
{
    if(connection==HMI_TEST_MODBUS){
        if(!live_link.rtu)return HMI_TEST_UNAVAILABLE;
        if(!comm_service_running())return HMI_TEST_DISCONNECTED;
        comm_live_data_t live;
        comm_service_snapshot(&live);
        return live.source==COMM_SOURCE_ALIVE?HMI_TEST_CONNECTED:HMI_TEST_DISCONNECTED;
    }
    if(live_link.rtu)return HMI_TEST_UNAVAILABLE;
    if(connection==HMI_TEST_WIFI)
        return comm_service_wifi_connected()?HMI_TEST_CONNECTED:HMI_TEST_DISCONNECTED;
    return comm_service_mqtt_broker_connected()?
        HMI_TEST_CONNECTED:HMI_TEST_DISCONNECTED;
}
static comm_kv_result_t live_value(void *context,const char *key,char *out,size_t cap)
{
    switch(live_link.rtu?hmi_live_link_get(&live_link,key,out,cap):hmi_live_config_get(context,key,out,cap)){
    case HMI_LIVE_VALUE_OK:return COMM_KV_OK;
    case HMI_LIVE_VALUE_ABSENT:return COMM_KV_ABSENT;
    default:return COMM_KV_ERROR;
    }
}
#endif
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
#include "hmi_climate_bench.h"
static hmi_gmr_config_t *bench_config;
#endif
#if CONFIG_HMI_MANIFEST_TEST_MODE
#include "test_manifest_owner.h"
static test_manifest_owner_t manifest_owner;
/* Explicit, bounded test-only address range; never seed production data. */
static bool boot_manifest(void *ctx,gmr_t *registry,uint16_t static_handles,
    const comm_span_t *spans,size_t count,uint64_t *revision)
{
    if(CONFIG_HMI_MANIFEST_TEST_BASE<0)return false;
    const gmr_ledger_config_t range={static_handles+1,32,
        (uint16_t)CONFIG_HMI_MANIFEST_TEST_BASE,GMR_LEDGER_TEXT_WORDS};
    const hmi_record_store_t store={hmi_storage_nvs(),"hmi_hwtest","climate_v1",4096};
    test_manifest_owner_t *owner=ctx;
    if(!test_manifest_owner_boot(owner,registry,static_handles,&range,spans,count,&store))
        return false;
    *revision=hmi_gmr_config_revision(owner->config);
    return true;
}
static int apply_manifest(void *ctx,uint64_t revision,const uint8_t *data,size_t length)
{
    const hmi_gmr_config_status_t result=test_manifest_owner_apply(ctx,revision,data,length);
    return result==HMI_GMR_CONFIG_OK || result==HMI_GMR_CONFIG_UNCHANGED ? 0 : (int)result;
}
#endif
#include "esp_check.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "graphics_port.h"
#include "hmi_startup_trace.h"
#include "hmi_board_pins.h"
#include "hmi_rgb_scan.h"
#include "hmi_timeline.h"
#include "diagnostics_manager.h"
#include "diagnostic_core_esp.h"
#include "diagnostic_ids.h"
#include "diagnostic_legacy.h"
#include "diagnostics_log.h"
#include "graphics_perf.h"
#include "gui_perf.h"
#include "esp_timer.h"
#include "task_load.h"
#include "history_writer.h"
#include "esp_system.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

static bool monotonic_ms(uint64_t *out)
{
    hmi_time_sample_t sample;
    if(!out||!hmi_time_read(hmi_time_esp(),false,&sample))return false;
    *out=sample.monotonic_ms;
    return true;
}

#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
/* Command paths continue to require the BSP's synchronized system clock. */
static bool trusted_utc_ms(void *context,int64_t *out)
{
    (void)context;
    hmi_time_sample_t sample;
    if(!out||!hmi_time_read(hmi_time_esp(),hmi_time_utc_trusted(),&sample)||!sample.utc_known)return false;
    *out=sample.utc_ms;
    return true;
}
/* Diagnostics copies the RTU anchor once per status update. The chart can
 * read it without taking the transport mutex on the GUI task. */
static portMUX_TYPE panel_clock_lock=portMUX_INITIALIZER_UNLOCKED;
static comm_panel_clock_t panel_clock;
static bool display_utc_ms(void *context,int64_t *out)
{
    portENTER_CRITICAL(&panel_clock_lock);
    const comm_panel_clock_t clock=panel_clock;
    portEXIT_CRITICAL(&panel_clock_lock);
    if(!clock.utc_ms)return trusted_utc_ms(context,out);
    uint64_t now;
    if(!out||!monotonic_ms(&now))return false;
    *out=comm_panel_utc_ms(clock,now);
    return *out>0;
}

/* Start SNTP once the Wi-Fi link is up. */
static void start_time_sync(void)
{
#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE)
    static bool started;
    if(started||!comm_service_running()||!comm_service_wifi_connected())return;
    started=hmi_time_sync_start(CONFIG_HMI_TIME_NTP_SERVER);
    if(started)ESP_LOGI("hmi","Time sync started");
    else if(CONFIG_HMI_TIME_NTP_SERVER[0])ESP_LOGW("hmi","Time sync could not start");
    else started=true;                  /* disabled: no server configured */
#endif
}
#endif
static hmi_diag_status_t status;
static hmi_diagnostics_t *diag;
static hmi_dcore_t *core;
/* BSP and Graphics report progress through the neutral trace hook; each step becomes a checkpoint. */
static void trace_to_core(void *context,uint32_t id)
{
    (void)context;
    (void)hmi_dcore_checkpoint(core,id);
}
/* Mirror a legacy report into the stable-ID core; the legacy report stays the source for the health view. */
static void fault_detail(hmi_diag_source_t source,uint32_t code,hmi_diag_severity_t severity,const int32_t *detail)
{
    uint64_t now;
    if(monotonic_ms(&now))(void)diagnostics_report(diag,source,code,severity,now);
    const uint32_t id=hmi_dcore_legacy_id(source,code);
    if(id)(void)hmi_dcore_report_dtc(core,id,detail,detail?sizeof *detail:0);
}
static void fault(hmi_diag_source_t source,uint32_t code,hmi_diag_severity_t severity)
{
    fault_detail(source,code,severity,NULL);
}
static void observe_fault(bool active,bool *previous,uint32_t code)
{
    if(active==*previous)return;
    if(active)fault(HMI_DIAG_COMMUNICATION,code,HMI_DIAG_WARNING);
    else{
        (void)diagnostics_clear(diag,HMI_DIAG_COMMUNICATION,code);
        const uint32_t id=hmi_dcore_legacy_id(HMI_DIAG_COMMUNICATION,code);
        if(id)(void)hmi_dcore_clear_dtc(core,id);
    }
    *previous=active;
}
static hmi_diag_reset_t reset_reason(void)
{
    switch(esp_reset_reason()){
    case ESP_RST_POWERON:return HMI_DIAG_RESET_POWER_ON;
    case ESP_RST_SW:return HMI_DIAG_RESET_SOFTWARE;
    case ESP_RST_PANIC:return HMI_DIAG_RESET_PANIC;
    case ESP_RST_INT_WDT:return HMI_DIAG_RESET_INT_WDT;
    case ESP_RST_TASK_WDT:return HMI_DIAG_RESET_TASK_WDT;
    case ESP_RST_WDT:return HMI_DIAG_RESET_OTHER_WDT;
    case ESP_RST_BROWNOUT:return HMI_DIAG_RESET_BROWNOUT;
    case ESP_RST_EXT:return HMI_DIAG_RESET_EXTERNAL;
    case ESP_RST_DEEPSLEEP:return HMI_DIAG_RESET_DEEP_SLEEP;
    case ESP_RST_UNKNOWN:return HMI_DIAG_RESET_UNKNOWN;
    default:return HMI_DIAG_RESET_OTHER;
    }
}
#if CONFIG_HMI_UI_PERF_COUNTERS
enum { SAMPLE_TASKS, SAMPLE_STATE, SAMPLE_INTERNAL, SAMPLE_PSRAM, SAMPLE_COUNT };
static sampling_cost_t costs[SAMPLE_COUNT];
#define SAMPLE_TIMED(id,operation) do { \
    const uint32_t start_us=(uint32_t)esp_timer_get_time(); \
    operation; \
    sampling_cost_add(&costs[id],start_us,(uint32_t)esp_timer_get_time()); \
} while(0)

static void log_sampling_costs(void)
{
    static const char *const names[SAMPLE_COUNT]={"tasks","state","internal","psram"};
    for(unsigned i=0;i<SAMPLE_COUNT;i++){
        const sampling_cost_t *c=&costs[i];
        ESP_LOGI("hmi_perf","HMI_SAMPLE name=%s n=%lu sum_us=%lu max_us=%lu at_us=%lu",
                 names[i],(unsigned long)c->count,(unsigned long)c->total,
                 (unsigned long)c->peak,(unsigned long)c->at);
    }
    memset(costs,0,sizeof costs);
}
#else
#define SAMPLE_TIMED(id,operation) do { operation; } while(0)
#endif

/* Per-task CPU and stack figures need FreeRTOS run-time statistics and the trace facility
 * (sdkconfig.defaults). Without them, or with more tasks than the table holds, the
 * metrics stay unknown instead of being guessed. Sampling suspends the scheduler for the
 * duration of one copy. Only sample while the user is inspecting System health. */
#if (configGENERATE_RUN_TIME_STATS==1)&&(configUSE_TRACE_FACILITY==1)
enum { MAX_TASKS=40 };
static TaskStatus_t raw_tasks[MAX_TASKS];
static EXT_RAM_BSS_ATTR hmi_task_sample_t task_samples[2][MAX_TASKS];
static size_t task_sample_count[2];
static unsigned task_sample_index;
static bool task_have_previous;
static uint32_t task_previous_total;
static bool sample_tasks(hmi_task_load_t *load,uint32_t *task_count)
{
    configRUN_TIME_COUNTER_TYPE total=0;
    UBaseType_t n;
    SAMPLE_TIMED(SAMPLE_STATE,n=uxTaskGetSystemState(raw_tasks,MAX_TASKS,&total));
    if(!n)return false;
    hmi_task_sample_t *cur=task_samples[task_sample_index];
    for(UBaseType_t i=0;i<n;i++){
        snprintf(cur[i].name,sizeof cur[i].name,"%s",raw_tasks[i].pcTaskName);
        cur[i].runtime=(uint32_t)raw_tasks[i].ulRunTimeCounter;
        cur[i].stack_free_bytes=(uint32_t)(raw_tasks[i].usStackHighWaterMark*sizeof(StackType_t));
    }
    task_sample_count[task_sample_index]=n;
    const unsigned other=task_sample_index^1u;
    const uint32_t total32=(uint32_t)total;
    hmi_task_load_compute(task_have_previous?task_samples[other]:NULL,task_sample_count[other],
        cur,n,total32-task_previous_total,load);
    task_previous_total=total32;
    task_have_previous=true;
    task_sample_index=other;
    *task_count=(uint32_t)n;
    return true;
}
#else
static bool sample_tasks(hmi_task_load_t *load,uint32_t *task_count)
{
    (void)load;(void)task_count;
    return false;
}
#endif
static void copy_name(char *to,const char *from)
{
    snprintf(to,HMI_DIAG_TASK_NAME_CAP,"%s",from);
}
static bool last_update_known;
static uint64_t last_update_ms;
static void publish_performance(bool periodic)
{
    static bool have_previous;
    static uint64_t previous_uptime_ms;
    static uint32_t previous_accepted;
    static uint32_t period_max_ms;
    hmi_diag_perf_t *perf=&status.perf;
    memset(perf,0,sizeof *perf);
    graphics_perf_snapshot_t frames;
    if(graphics_perf_read(&frames)&&frames.valid){
        perf->graphics_known=true;
        perf->fps_x10=frames.fps_x10;
        perf->render_avg_us=frames.render_avg_us;
        perf->render_max_us=frames.render_max_us;
        perf->render_worst_us=frames.render_worst_us;
        perf->slow_frames=frames.slow_frames;
        perf->frames_total=frames.frames_total;
    }
    /* Free before minimum: the minimum only falls, so it can never exceed a free size read earlier. */
    const bool details=periodic&&diagnostics_details_requested(diag);
    perf->largest_known=details;
    perf->memory_known=true;
    perf->internal_free=heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    perf->internal_min=heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    if(details)SAMPLE_TIMED(SAMPLE_INTERNAL,perf->internal_largest=heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    perf->psram_known=heap_caps_get_total_size(MALLOC_CAP_SPIRAM)>0;
    if(perf->psram_known){
        perf->psram_free=heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        perf->psram_min=heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
        if(details)SAMPLE_TIMED(SAMPLE_PSRAM,perf->psram_largest=heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    }
    hmi_task_load_t load;
    uint32_t task_count=0;
    bool tasks_ok=false;
    if(details)SAMPLE_TIMED(SAMPLE_TASKS,tasks_ok=sample_tasks(&load,&task_count));
#if (configGENERATE_RUN_TIME_STATS==1)&&(configUSE_TRACE_FACILITY==1)
    /* CPU deltas need adjacent samples, never span a closed view or failed read. */
    if(!tasks_ok)task_have_previous=false;
#endif
    if(tasks_ok){
        perf->cpu_known=load.cpu_known;
        if(load.cpu_known){
            for(unsigned c=0;c<HMI_DIAG_CORES;c++)perf->cpu_load_pct[c]=load.core_load_pct[c];
            perf->busiest_pct=load.busiest_pct;
            copy_name(perf->busiest_task,load.busiest);
        }
        perf->stack_known=load.stack_known;
        if(load.stack_known){
            perf->stack_min_free_bytes=load.stack_min_free_bytes;
            copy_name(perf->stack_min_task,load.stack_min);
            perf->task_count=task_count;
        }
    }
    perf->reset_known=true;
    perf->reset_reason=reset_reason();
    /* Status period and update rate are only meaningful between two periodic samples; the
     * extra publications during startup would otherwise register as one huge gap. */
    perf->status_period_max_ms=period_max_ms;
    if(periodic&&status.uptime_known){
        if(have_previous&&status.uptime_ms>previous_uptime_ms){
            const uint64_t gap=status.uptime_ms-previous_uptime_ms;
            const uint32_t gap32=gap>UINT32_MAX?UINT32_MAX:(uint32_t)gap;
            if(gap32>period_max_ms)period_max_ms=gap32;
            perf->status_period_max_ms=period_max_ms;
            uint32_t rate;
            if(status.comm_known&&hmi_rate_per_s_x10(previous_accepted,status.updates_accepted,gap,&rate)){
                perf->rate_known=true;
                perf->updates_per_s_x10=rate;
            }
        }
        have_previous=true;
        previous_uptime_ms=status.uptime_ms;
        previous_accepted=status.updates_accepted;
    }
    if(status.comm_known&&status.uptime_known&&last_update_known&&status.uptime_ms>=last_update_ms){
        perf->update_age_known=true;
        perf->update_age_ms=status.uptime_ms-last_update_ms;
    }
}
static void publish_status(bool periodic)
{
    static bool lost,layout_fault;
    status.uptime_known=monotonic_ms(&status.uptime_ms);
    status.utc_ms=0;
    status.heap_known=true;
    status.heap_free_bytes=esp_get_free_heap_size();
    status.heap_min_bytes=esp_get_minimum_free_heap_size();
    if(comm_service_running()){
        comm_diagnostics_t counters;
        comm_live_data_t live;
        comm_service_diagnostics(&counters);
        comm_service_snapshot(&live);
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
        portENTER_CRITICAL(&panel_clock_lock);
        panel_clock=live.panel_clock;
        portEXIT_CRITICAL(&panel_clock_lock);
#endif
        status.comm_known=true;
        status.wifi_ready=counters.wifi_ready;
        status.wifi_rssi=counters.wifi_rssi;
        status.wifi_channel=counters.wifi_channel;
        status.wifi_loss_ms=counters.wifi_loss_ms;
        status.mqtt_loss_ms=counters.mqtt_loss_ms;
        status.wifi_reason=counters.wifi_reason;
        status.join_reason=counters.join_reason;
        status.radio_restarts=counters.radio_restarts;
        status.mqtt_connected=counters.transport==COMM_TRANSPORT_MQTT && counters.connected;
        status.transport=counters.transport==COMM_TRANSPORT_MQTT?HMI_DIAG_MQTT:HMI_DIAG_RTU;
        status.source=live.source==COMM_SOURCE_ALIVE?HMI_DIAG_SOURCE_ALIVE:
            live.source==COMM_SOURCE_LOST?HMI_DIAG_SOURCE_LOST:HMI_DIAG_SOURCE_NO_DATA;
        status.updates_accepted=counters.updates_accepted;status.updates_rejected=counters.updates_rejected;
        status.heartbeats=counters.heartbeats;status.rtu_crc_errors=counters.rtu_crc_errors;
        status.mqtt_bad_payload=counters.mqtt_bad_payload;status.gmr_write_failures=counters.gmr_write_failures;
        status.rtu_frames_ok=counters.rtu_frames_ok;status.rtu_bad_frames=counters.rtu_bad_frames;
        status.mqtt_messages=counters.mqtt_messages;status.mqtt_sessions=counters.mqtt_sessions;
        status.mqtt_dropped_disconnected=counters.mqtt_dropped_disconnected;
        last_update_known=false;last_update_ms=0;
        for(unsigned i=0;i<live.count&&i<COMM_MAX_SIGNALS;i++){
            if(live.signals[i].state==COMM_STATE_MISSING)continue;
            if(!last_update_known||live.signals[i].updated_ms>last_update_ms)last_update_ms=live.signals[i].updated_ms;
            last_update_known=true;
        }
        const bool source_lost=live.source==COMM_SOURCE_LOST;
        const bool layout=counters.rtu_directory_layout_fault!=0;
        observe_fault(source_lost,&lost,HMI_DIAG_ERR_SOURCE_LOST);
        observe_fault(layout,&layout_fault,HMI_DIAG_ERR_DIRECTORY_LAYOUT);
        status.communication=(source_lost||layout)?HMI_COMPONENT_DEGRADED:
            live.source==COMM_SOURCE_ALIVE?HMI_COMPONENT_READY:HMI_COMPONENT_STARTING;
    }
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    if(status.uptime_known)(void)display_utc_ms(NULL,&status.utc_ms);
#endif
    if(status.graphics==HMI_COMPONENT_READY){
        const bool degraded=status.registry==HMI_COMPONENT_FAILED||
            status.configuration==HMI_COMPONENT_FAILED||status.communication==HMI_COMPONENT_FAILED||
            status.communication==HMI_COMPONENT_DEGRADED;
        status.system=degraded?HMI_COMPONENT_DEGRADED:HMI_COMPONENT_READY;
    }
    publish_performance(periodic);
    const hmi_diag_result_t result=diagnostics_publish_status(diag,&status);
    static bool rejected_logged;
    if(result!=HMI_DIAG_OK&&!rejected_logged){
        rejected_logged=true; /* A rejected status keeps the previous snapshot; say so once. */
        ESP_LOGW("hmi","Diagnostics status rejected: %d",(int)result);
    }
}
#ifndef CONFIG_HMI_DIAG_LOG_INTERVAL_S
#define CONFIG_HMI_DIAG_LOG_INTERVAL_S 0
#endif
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
/* Keep UART formatting out of the scan interrupt, GUI and flash writers.
 * Drain a bounded number even when rendering is persistently slow. */
static void log_timeline(void)
{
    hmi_history_cycle_t save;
    if(hmi_timeline_history_pop(&save)){
        ESP_LOGI("hmi_perf","HMI_HISTORY id=%" PRIu32 " us=%" PRIu64 " dur_us=%" PRIu64
                 " init=%d retry=%d pages=%" PRIu32 " bytes=%" PRIu32 " write_us=%" PRIu64
                 " max_us=%" PRIu32 " slow=%" PRIu32 " index=%d result=%" PRIu32
                 " omitted=%" PRIu32 " refresh_omitted=%" PRIu32 " slow_refresh=%" PRIu32
                 " max_refresh_us=%" PRIu32 " dropped=%" PRIu32,
                 save.id,save.us,save.dur_us,save.init,save.retry,save.pages,save.bytes,save.write_us,
                 save.max_us,save.slow,save.index,save.result,save.omitted,save.refresh_omitted,
                 save.slow_refresh,save.max_refresh_us,save.dropped);
    }
    static const struct {const char *name,*a,*b;} labels[]={
        [HMI_EVT_PAGE]={"page","a","b"},
        [HMI_EVT_SLOT]={"slot","steps","utc"},
        [HMI_EVT_REBASE]={"rebase","a","b"},
        [HMI_EVT_CHART]={"chart","scroll","animate"},
        [HMI_EVT_PAINT]={"paint","first","width"},
        [HMI_EVT_REFRESH]={"refresh","slow","render_us"},
        [HMI_EVT_HISTORY]={"nvs_history","bytes","ok"},
        [HMI_EVT_CONFIG]={"nvs_config","bytes","ok"},
        [HMI_EVT_RECORD]={"nvs_record","bytes","ok"},
        [HMI_EVT_UI]={"nvs_ui","bytes","ok"},
        [HMI_EVT_RGB]={"rgb","eof","expected"},
    };
    hmi_event_t e;
    for(unsigned i=0;i<8 && hmi_timeline_pop(&e);i++){
        ESP_LOGI("hmi_perf","HMI_EVT id=%" PRIu32 " us=%" PRIu64 " page=%s kind=%s"
                 " seq=%" PRIu32 " dur_us=%" PRIu32 " %s=%" PRIu32 " %s=%" PRIu32,
                 e.id,e.us,e.page?e.page:"Boot",labels[e.kind].name,e.seq,e.dur_us,
                 labels[e.kind].a,e.a,labels[e.kind].b,e.b);
    }
    static uint32_t previous;
    const uint32_t dropped=hmi_timeline_dropped();
    if(dropped!=previous){
        ESP_LOGW("hmi_perf","HMI_EVT_LOSS dropped=%" PRIu32,dropped);
        previous=dropped;
    }
}
#endif
/* Serial console line with every metric, for debugging without the display. */
static void log_performance(void)
{
#if CONFIG_IDF_TARGET_ESP32S3 && CONFIG_LCD_RGB_RESTART_IN_VSYNC
    ESP_LOGI("hmi_perf","HMI_RGB seq=%" PRIu32 " bad=%" PRIu32 " longest=%" PRIu32,
             hmi_rgb_read(&hmi_rgb_scan.seq),hmi_rgb_read(&hmi_rgb_scan.bad),
             hmi_rgb_read(&hmi_rgb_scan.longest));
#endif
    static EXT_RAM_BSS_ATTR hmi_diag_snapshot_t snapshot;
    static EXT_RAM_BSS_ATTR char line[HMI_DIAG_LOG_LINE_CAP];
    if(diagnostics_snapshot(diag,&snapshot)==HMI_DIAG_OK&&diagnostics_format_log_line(&snapshot,line,sizeof line))
        ESP_LOGI("hmi_perf","%s",line);
    else ESP_LOGW("hmi_perf","performance line unavailable");
    /* Optional interval detail (#114); the original HMI_PERF line above stays unchanged. Counters and
     * spans are cumulative and wrap, so each window is the difference to the previous log call. */
    static EXT_RAM_BSS_ATTR char detail_line[HMI_DIAG_DETAIL_LINE_CAP];
    static EXT_RAM_BSS_ATTR graphics_perf_interval_t window;
    static hmi_diag_interval_detail_t detail;
    static gui_perf_snapshot_t gui_prev;
    static graphics_perf_span_t gfx_prev[GRAPHICS_SPAN_COUNT];
    memset(&detail,0,sizeof detail);
    if(graphics_perf_interval_read(&window,NULL)&&window.valid){
        detail.known=true;
        detail.samples=window.samples;detail.overflow=window.overflow;detail.idle_gaps=window.idle_gaps;
        detail.p50_us=window.p50_us;detail.p95_us=window.p95_us;detail.p99_us=window.p99_us;
        detail.max_us=window.max_us;
        _Static_assert((int)HMI_DIAG_INTERVAL_BINS==(int)GRAPHICS_PERF_BINS,"interval bin count mismatch");
        memcpy(detail.bins,window.bins,sizeof detail.bins);
    }
    graphics_perf_span_t gfx[GRAPHICS_SPAN_COUNT];
    if(graphics_perf_spans_read(gfx)){
        static const unsigned map[GRAPHICS_SPAN_COUNT]={HMI_DIAG_SPAN_RENDER,HMI_DIAG_SPAN_FLUSH,HMI_DIAG_SPAN_WAIT};
        for(unsigned i=0;i<GRAPHICS_SPAN_COUNT;i++){
            hmi_diag_span_t *o=&detail.span[map[i]];
            o->known=gfx[i].count>0;                     /* never observed: unavailable, not zero */
            o->count=gfx[i].count-gfx_prev[i].count;
            o->sum_us=gfx[i].sum_us-gfx_prev[i].sum_us;
            o->max_us=gfx[i].max_us;
            gfx_prev[i]=gfx[i];
        }
    }
#if CONFIG_HMI_UI_PERF_COUNTERS
    log_sampling_costs();
    gui_perf_snapshot_t gui_now,gui_delta;
    gui_perf_read(&gui_now);
    gui_perf_delta(&gui_now,&gui_prev,&gui_delta);
    gui_prev=gui_now;
    detail.ui_known=true;
    detail.ui_cb=gui_delta.counter[GUI_PERF_ANIM_CALLBACKS];
    detail.ui_draw=gui_delta.counter[GUI_PERF_ANIM_DRAWS];
    detail.ui_phase=gui_delta.counter[GUI_PERF_ANIM_PHASES];
    detail.ui_rect=gui_delta.counter[GUI_PERF_RECTS];
    detail.ui_area=gui_delta.area_px;
    detail.ui_full=gui_delta.counter[GUI_PERF_FULL_BODY];
    detail.ui_chart=gui_delta.counter[GUI_PERF_CHART_BUILDS];
    detail.ui_skip=gui_delta.counter[GUI_PERF_CULLED];
    static const struct { unsigned from,to; } ui_map[]={
        {GUI_PERF_SPAN_GMR_READ,HMI_DIAG_SPAN_GMR_READ},{GUI_PERF_SPAN_HISTORY_ADD,HMI_DIAG_SPAN_HISTORY_ADD},
        {GUI_PERF_SPAN_HISTORY_VIEW,HMI_DIAG_SPAN_HISTORY_VIEW},{GUI_PERF_SPAN_HISTORY_ENCODE,HMI_DIAG_SPAN_HISTORY_ENCODE},
        {GUI_PERF_SPAN_UI_APPLY,HMI_DIAG_SPAN_APPLY}};
    for(size_t i=0;i<sizeof ui_map/sizeof *ui_map;i++){
        hmi_diag_span_t *o=&detail.span[ui_map[i].to];
        const gui_perf_span_t *c=&gui_now.span[ui_map[i].from];
        o->known=c->count>0;
        o->count=gui_delta.span[ui_map[i].from].count;
        o->sum_us=gui_delta.span[ui_map[i].from].sum_us;
        o->max_us=c->max_us;
    }
#endif
    if(diagnostics_format_detail_line(snapshot.status.uptime_known,snapshot.status.uptime_ms,&detail,detail_line,
        sizeof detail_line))ESP_LOGI("hmi_perf","%s",detail_line);
}
/* One record per build family. Ordinary UI NVS is never erased on failure. */
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
#define DTC_KEY "bench"
#elif CONFIG_HMI_MANIFEST_TEST_MODE
#define DTC_KEY "hwtest"
#elif CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE
#define DTC_KEY "live"
#else
#define DTC_KEY "production"
#endif

static EXT_RAM_BSS_ATTR uint8_t history_readback[HMI_DTC_RECORD_CAP];

static void restore_dtc_history(void)
{
    size_t n=0;
    hmi_storage_result_t result=hmi_storage_read(hmi_storage_nvs(),"hmi_dtc",DTC_KEY,
                                                history_readback,sizeof history_readback,&n);
    if(result==HMI_STORAGE_NOT_FOUND){
        (void)hmi_dtc_history_restore(NULL,0);
        return;
    }
    if(result!=HMI_STORAGE_OK || !n || !hmi_dtc_history_restore(history_readback,n)){
        (void)hmi_dtc_history_restore(NULL,1);
        ESP_LOGW("hmi","DTC history unavailable, using RAM only");
    }
}

static bool save_dtc_history(const uint8_t *record,size_t size)
{
    const hmi_storage_port_t *port=hmi_storage_nvs();
    const hmi_storage_result_t result=hmi_storage_commit(port,"hmi_dtc",DTC_KEY,record,size);
    if(result!=HMI_STORAGE_OK && result!=HMI_STORAGE_COMMIT_UNKNOWN)return false;
    size_t n=0;
    return hmi_storage_read(port,"hmi_dtc",DTC_KEY,history_readback,sizeof history_readback,&n)==HMI_STORAGE_OK
        && n==size && memcmp(record,history_readback,n)==0;
}

static void diagnostics_task(void *context)
{
    (void)context;
    unsigned seconds=0;
    uint32_t history_seconds=0;
    for(;;){
        vTaskDelay(pdMS_TO_TICKS(1000));
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
        log_timeline();
#endif
        publish_status(true);
        hmi_dtc_history_tick(core,++history_seconds,save_dtc_history);
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
        start_time_sync();
#endif
        if(CONFIG_HMI_DIAG_LOG_INTERVAL_S>0&&++seconds>=(unsigned)CONFIG_HMI_DIAG_LOG_INTERVAL_S){
            seconds=0;
            log_performance();
        }
    }
}
/* Capability-specific measurements distinguish internal memory pressure from
 * available PSRAM; total free heap alone hides both fragmentation and imbalance. */
static void log_ui_heap(const char *phase)
{
    const uint32_t internal=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    const uint32_t external=MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT;
    ESP_LOGI("hmi","UI heap %s: internal free=%lu largest=%lu; PSRAM free=%lu largest=%lu",
        phase,
        (unsigned long)heap_caps_get_free_size(internal),
        (unsigned long)heap_caps_get_largest_free_block(internal),
        (unsigned long)heap_caps_get_free_size(external),
        (unsigned long)heap_caps_get_largest_free_block(external));
}
#ifdef CONFIG_HMI_HA_REGENERATION
static bool submit_regeneration(void)
{
    int64_t utc;
    return trusted_utc_ms(NULL,&utc) && utc>0 && comm_service_regeneration_submit((uint64_t)utc);
}

static bool submit_service(unsigned slot)
{
    int64_t utc;
    return trusted_utc_ms(NULL,&utc) && utc>0 && comm_service_maintenance_submit(slot,(uint64_t)utc);
}

static product_regen_state_t poll_action(unsigned slot,product_service_log_t *history)
{
    comm_action_result_t result;
    int64_t utc;
    if(slot){
        ha_log_t log;
        if(!comm_service_maintenance_status(slot,&result,history?&log:NULL))return PRODUCT_REGEN_BLOCKED;
        if(history){
            _Static_assert(sizeof history->rows==sizeof log.rows,"Maintenance history size mismatch");
            history->valid=log.valid;
            history->mask=log.mask;
            history->count=log.count;
            memcpy(history->rows,log.rows,sizeof log.rows);
        }
    }else if(!comm_service_regeneration_status(&result))return PRODUCT_REGEN_BLOCKED;
    switch(result.state){
    case COMM_ACTION_QUEUED:case COMM_ACTION_SENT:return PRODUCT_REGEN_PENDING;
    case COMM_ACTION_ACCEPTED:return PRODUCT_REGEN_REQUESTED;
    case COMM_ACTION_TIMEOUT:case COMM_ACTION_UNKNOWN:return PRODUCT_REGEN_UNKNOWN;
    default:break;
    }
    if(!result.ready || !trusted_utc_ms(NULL,&utc))return PRODUCT_REGEN_BLOCKED;
    return result.state==COMM_ACTION_REJECTED?PRODUCT_REGEN_REJECTED:PRODUCT_REGEN_READY;
}

static product_regen_state_t poll_regeneration(void)
{
    return poll_action(0,NULL);
}

static const product_service_port_t service_port={.submit=submit_service,.poll=poll_action};
static const product_regen_port_t regen_port={.submit=submit_regeneration,.poll=poll_regeneration};
#endif

#if CONFIG_HMI_MAIN_VALVE_CONTROL
static char valve_request_id[33];

static bool submit_valve_checked(product_valve_command_t command,uint32_t session)
{
    uint64_t now;
    if(!monotonic_ms(&now))return false;
    const gmr_water_t water=gmr_water_read(now);
    if(command!=PRODUCT_VALVE_RELEASE){
        const bool clock_ok=hmi_time_utc_trusted();
        if(!clock_ok || !gmr_water_control_fresh(&water,now)){
            ESP_LOGW("water","HMI_HOLD submit_block=%s",clock_ok?"water_stale":"clock_untrusted");
            return false;
        }
    }
    comm_action_result_t sent;
    comm_action_t action;
    switch(command){
    case PRODUCT_VALVE_ON:
        if(!gmr_water_manual_on(&water))return false;
        action=COMM_MAIN_VALVE_ON;
        break;
    case PRODUCT_VALVE_OFF:
        if(!gmr_water_can_stop(&water))return false;
        action=COMM_MAIN_VALVE_OFF;
        break;
#if CONFIG_HMI_GATEWAY_VALVE
    case PRODUCT_VALVE_OPEN_PRESS:
        if(!gmr_water_live_request(&water)){
            ESP_LOGW("water","HMI_HOLD submit_block=guard_changed");
            return false;
        }
        action=COMM_MAIN_VALVE_OPEN_PRESS;
        break;
    case PRODUCT_VALVE_HOLD:case PRODUCT_VALVE_DISARM:
        if(!gmr_water_live_request(&water)){
            ESP_LOGW("water","HMI_HOLD submit_block=guard_changed");
            return false;
        }
        action=command==PRODUCT_VALVE_HOLD?COMM_MAIN_VALVE_HOLD:COMM_MAIN_VALVE_DISARM;
        break;
    case PRODUCT_VALVE_RELEASE:action=COMM_MAIN_VALVE_RELEASE;break;
#endif
    default:return false;
    }
    if(session){
#ifdef HMI_CABINET_CONTROL
        if(session!=water.manual_session || !comm_service_cabinet_manual(action,session,&sent))return false;
#else
        return false;
#endif
    }else if(!comm_service_action_submit(action,0,&sent))return false;
    memcpy(valve_request_id,sent.request_id,sizeof valve_request_id);
    return true;
}

static bool submit_valve(product_valve_command_t command)
{
    return submit_valve_checked(command,0);
}

static product_valve_state_t poll_valve(void)
{
    comm_action_result_t status;
    static bool previously_ready;
    const bool read=comm_service_action_status(&status);
    if(!read || !status.ready || !hmi_time_utc_trusted()){
        if(previously_ready)
            ESP_LOGW("water","HMI_HOLD poll_lost=%s",!read?"status_unavailable":
                     !status.ready?"transport_not_ready":"clock_untrusted");
        previously_ready=false;
        return PRODUCT_VALVE_OFFLINE;
    }
    previously_ready=true;
    if(status.state==COMM_ACTION_QUEUED || status.state==COMM_ACTION_SENT ||
       status.state==COMM_ACTION_ACCEPTED)return PRODUCT_VALVE_PENDING;
    if(!valve_request_id[0])return PRODUCT_VALVE_READY;
    if(strcmp(status.request_id,valve_request_id))return PRODUCT_VALVE_UNKNOWN;
    switch(status.state){
    case COMM_ACTION_REJECTED:return PRODUCT_VALVE_REJECTED;
    case COMM_ACTION_OBSERVED:return PRODUCT_VALVE_OBSERVED;
    default:return PRODUCT_VALVE_UNKNOWN;
    }
}
#ifdef HMI_CABINET_CONTROL
#include "private/cabinet_port.h"
#endif
static const product_valve_port_t valve_port={
    .submit=submit_valve,.poll=poll_valve,
#if CONFIG_HMI_GATEWAY_VALVE
    .supports_disarm=true,
#ifdef CONFIG_HMI_PANEL_DEV_REQUEST_ONLY
    .live_request_only=true,
#endif
#endif
};
#endif

#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE) && !CONFIG_HMI_DEVELOPMENT_SIMULATOR
#include "display_policy.h"
#include "gmr_water.h"
static bool display_requested(uint64_t now)
{
    static bool room_wet, group_wet;
    const gmr_presence_t presence = gmr_presence_read(now);
    /* Ignore stale dry readings. Keep an observed leak visible until
     * an authoritative clear, including across broker reconnects. */
    const gmr_water_t w = gmr_water_read(now);
    if (w.state == GMR_WATER_LIVE) {
        if (w.leak != GMR_WATER_UNKNOWN) room_wet = w.leak == GMR_WATER_WET;
        if (w.group_leak != GMR_WATER_UNKNOWN) group_wet = w.group_leak == GMR_WATER_WET;
    }
    if (display_auto_light(presence, now, room_wet || group_wet)) return true;
    hmi_diag_error_t errors[HMI_DIAG_MAX_ERRORS];
    size_t count = 0;
    bool critical = diagnostics_query_active(diagnostics_global(), errors,
                                            HMI_DIAG_MAX_ERRORS, &count) != HMI_DIAG_OK;
    if (!critical) {
        for (size_t i = 0; i < count; ++i)
            if (errors[i].severity == HMI_DIAG_CRITICAL) critical = true;
    }
    return critical;
}
#endif

static bool create_ui(void *context)
{
    (void)context;
    (void)hmi_dcore_checkpoint(core,HMI_DID_SYS_UI_CREATE_BEGIN);
    ESP_LOGI("hmi","Create product UI");
    log_ui_heap("before");
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    const bool created=product_ui_create(monotonic_ms,bench_config);
#elif CONFIG_HMI_MANIFEST_TEST_MODE
    const bool created=product_ui_create(monotonic_ms,manifest_owner.config);
#else
    const bool created=product_ui_create(monotonic_ms,NULL);
#endif
#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE) && !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    if (created && !graphics_bind_backlight(display_requested,gmr_cabinet_display))
        ESP_LOGW("hmi", "Display wake unavailable, leaving backlight on");
#endif
    log_ui_heap("after");
    if(created)(void)hmi_dcore_checkpoint(core,HMI_DID_SYS_UI_CREATE_DONE);
    if(created)ESP_LOGI("hmi","Product UI created");
    else ESP_LOGE("hmi","Product UI creation failed");
    return created;
}
static uint64_t perf_clock_us(void){return (uint64_t)esp_timer_get_time();}
void system_manager_start(void)
{
    gui_perf_set_clock(perf_clock_us);
    ESP_LOGI("hmi","System startup: reset reason=%d (esp_reset_reason_t)",(int)esp_reset_reason());
    diag=diagnostics_global();
    core=diagnostic_core_global();
    (void)hmi_dcore_checkpoint(core,HMI_DID_SYS_STARTUP_BEGIN);
    hmi_startup_trace_install(trace_to_core,NULL);
    status.system=HMI_COMPONENT_STARTING;
    status.registry=HMI_COMPONENT_STARTING;status.configuration=HMI_COMPONENT_STARTING;
    status.graphics=HMI_COMPONENT_STARTING;status.communication=HMI_COMPONENT_STARTING;
    const esp_app_desc_t *app=esp_app_get_description();
    if(app)snprintf(status.version,sizeof status.version,"%.*s",(int)sizeof status.version-1,app->version);
    publish_status(false);
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    /* Separate bench-only namespace and synthetic range. Never load these
     * records into production or enable real communication. */
    if(product_ui_prepare_bench()){
        status.registry=HMI_COMPONENT_READY;
        const hmi_record_store_t store={hmi_storage_nvs(),"hmi_bench","climate_v1",4096};
        const hmi_gmr_config_status_t boot=hmi_climate_bench_boot(gmr_global(),&store,&bench_config);
        status.configuration=boot==HMI_GMR_CONFIG_OK?HMI_COMPONENT_READY:HMI_COMPONENT_FAILED;
        if(boot!=HMI_GMR_CONFIG_OK){
            fault_detail(HMI_DIAG_CONFIGURATION,HMI_DIAG_ERR_BOOT,HMI_DIAG_ERROR,&(const int32_t){(int32_t)boot});
            ESP_LOGW("hmi","Bench climate configuration unavailable: %d",(int)boot);
        }
    }else{
        status.registry=HMI_COMPONENT_FAILED;status.configuration=HMI_COMPONENT_DISABLED;
        fault(HMI_DIAG_REGISTRY,HMI_DIAG_ERR_BOOT,HMI_DIAG_ERROR);
        ESP_LOGW("hmi","Bench telemetry registration failed");
    }
#else
    /* Register canonical production telemetry even if transport is disabled.
     * The shared bridge bootstrap remains the single descriptor definition.
     * No topics, addresses or transport permission are commissioned here. */
    const bool energy_registered=comm_gmr_bootstrap_energy(gmr_global())==GMR_OK;
    status.configuration=HMI_COMPONENT_DISABLED; /* dynamic production config not commissioned */
    status.registry=energy_registered?HMI_COMPONENT_READY:HMI_COMPONENT_FAILED;
    if(!energy_registered){
        fault(HMI_DIAG_REGISTRY,HMI_DIAG_ERR_BOOT,HMI_DIAG_ERROR);
        ESP_LOGW("hmi","Energy registry bootstrap failed");
    }
#if CONFIG_HMI_MANIFEST_TEST_MODE
    if(energy_registered){
        const comm_manifest_owner_t hooks={&manifest_owner,boot_manifest,apply_manifest};
        const comm_error_t prepared=comm_service_prepare_manifest(&hooks);
        status.configuration=prepared==COMM_OK?HMI_COMPONENT_READY:HMI_COMPONENT_FAILED;
        if(prepared!=COMM_OK){
            fault_detail(HMI_DIAG_CONFIGURATION,HMI_DIAG_ERR_BOOT,HMI_DIAG_ERROR,&(const int32_t){(int32_t)prepared});
            ESP_LOGW("hmi","Isolated manifest owner not ready: %s",comm_error_name(prepared));
        }
    }
#endif
#endif
    uint64_t cabinet_now=0;
    const uint32_t cabinet_session=esp_random();
    if(!monotonic_ms(&cabinet_now)||
       !gmr_cabinet_start(gmr_global(),cabinet_session?cabinet_session:1,cabinet_now))
        ESP_LOGW("hmi","Cabinet telemetry unavailable");
    ESP_LOGI("hmi","Start graphics: free heap=%lu, minimum free heap=%lu",
        (unsigned long)esp_get_free_heap_size(),(unsigned long)esp_get_minimum_free_heap_size());
    (void)hmi_dcore_checkpoint(core,HMI_DID_SYS_GRAPHICS_START);
#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE) || CONFIG_HMI_MAIN_VALVE_CONTROL
    /* Leave internal RAM for Wi-Fi and task stacks. Capability-specific
     * allocations still use their explicit heap capabilities. */
    heap_caps_malloc_extmem_enable(0);
#endif
#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE)
    /* Capture boot configuration before the editor becomes interactive. */
    const hmi_live_config_status_t selection=hmi_live_link_load(hmi_storage_comm_nvs(),&live_link);
    const hmi_live_config_status_t loaded=selection==HMI_LIVE_CONFIG_FAILED?HMI_LIVE_CONFIG_FAILED:
        live_link.rtu?HMI_LIVE_CONFIG_LOADED:hmi_live_config_load(hmi_storage_comm_nvs(),&live_config);
    if(loaded==HMI_LIVE_CONFIG_LOADED){
        /* One topic feeds every value (#104); a field it leaves out is shown as missing. */
        const bool energy=live_link.rtu || live_config.t_energy[0]!=0;
        product_ui_configure_energy(energy,energy,energy);
    }
    hmi_live_editor_bind(hmi_storage_comm_nvs());
    size_t link_count=0;
    const int *link_reserved=hmi_board_reserved_gpios(&link_count);
    hmi_live_editor_bind_rtu(comm_service_rtu_pins_ready(link_reserved,link_count));
    hmi_import_bind(hmi_usb_import_read);
#endif
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    size_t cabinet_size=0;
    const uint8_t *cabinet=hmi_storage_cabinet_map(&cabinet_size);
    if(cabinet && product_ui_load_cabinet(cabinet,cabinet_size))
        ESP_LOGI("hmi","Cabinet inventory loaded from data partition");
    /* Energy chart history survives restarts once UTC is known (#100). */
    product_ui_bind_energy_history(history_writer_start(display_utc_ms));
#endif
    restore_dtc_history();
#if CONFIG_HMI_MAIN_VALVE_CONTROL
    if(!live_link.rtu && selection!=HMI_LIVE_CONFIG_FAILED){
        product_ui_bind_main_valve(&valve_port);
#ifdef CONFIG_HMI_HA_REGENERATION
        product_ui_bind_regeneration(&regen_port);
        product_ui_bind_maintenance(&service_port);
#endif
#ifdef HMI_CABINET_CONTROL
        cabinet_bind_relays(&cabinet_port);
#endif
    }
#endif
#if CONFIG_IDF_TARGET_ESP32S3 && CONFIG_LCD_RGB_RESTART_IN_VSYNC && CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
    hmi_rgb_scan.anomaly=hmi_timeline_rgb;
#endif
    const graphics_status_t graphics=graphics_start(create_ui,NULL);
    status.graphics=graphics==GRAPHICS_READY?HMI_COMPONENT_READY:HMI_COMPONENT_FAILED;
    if(graphics!=GRAPHICS_READY){
        status.system=HMI_COMPONENT_FAILED;
        fault_detail(HMI_DIAG_GRAPHICS,HMI_DIAG_ERR_BOOT,HMI_DIAG_CRITICAL,&(const int32_t){(int32_t)graphics});
        publish_status(false);
        hmi_dtc_history_tick(core,0,save_dtc_history);
        ESP_LOGE("hmi","Graphics startup failed: %d",(int)graphics);
    }
    ESP_ERROR_CHECK(graphics==GRAPHICS_READY?ESP_OK:ESP_FAIL);
    ESP_LOGI("hmi","Graphics startup complete");

#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    /* Bench firmware owns its registry through the simulator only. It never
     * starts real communication, even if a stale NVS configuration enables it. */
    status.communication=HMI_COMPONENT_DISABLED;
    ESP_LOGI("hmi","Development simulator; real communication disabled");
#else
    if(energy_registered){
    size_t reserved_count=0;
    const int *reserved_gpios=hmi_board_reserved_gpios(&reserved_count);
    /* Telemetry input is optional: a refusal to start never affects the display. */
#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE)
    comm_error_t comm;
    if(loaded==HMI_LIVE_CONFIG_LOADED){
        status.configuration=HMI_COMPONENT_READY;
        comm=comm_service_start_with_source(reserved_gpios,reserved_count,live_value,&live_config);
    }else if(loaded==HMI_LIVE_CONFIG_ABSENT){
        /* Compatibility: older private provisioning uses separate strings. */
        comm=comm_service_start(reserved_gpios,reserved_count);
    }else{
        status.configuration=HMI_COMPONENT_FAILED;
        fault_detail(HMI_DIAG_CONFIGURATION,HMI_DIAG_ERR_BOOT,HMI_DIAG_ERROR,&(const int32_t){(int32_t)loaded});
        comm=COMM_ERR_SETTING;
    }
#else
    const comm_error_t comm = comm_service_start(reserved_gpios,reserved_count);
#endif
    status.communication=comm==COMM_OK?HMI_COMPONENT_STARTING:
        comm==COMM_ERR_DISABLED?HMI_COMPONENT_DISABLED:HMI_COMPONENT_FAILED;
    if(comm!=COMM_OK&&comm!=COMM_ERR_DISABLED){
        fault_detail(HMI_DIAG_COMMUNICATION,HMI_DIAG_ERR_BOOT,HMI_DIAG_ERROR,&(const int32_t){(int32_t)comm});
        ESP_LOGW("hmi","communication service not started: %s",comm_error_name(comm));
    }
    }else status.communication=HMI_COMPONENT_DISABLED;
#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE)
    hmi_live_editor_bind_scanner(live_link.rtu?NULL:comm_service_wifi_scan);
    hmi_live_editor_bind_test(test_live_connection);
#endif
#endif
#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE)
    /* The driver owns its validated snapshot; avoid retaining a second copy. */
    volatile unsigned char *secret=(volatile unsigned char *)&live_config;
    for(size_t i=0;i<sizeof live_config;i++)secret[i]=0;
#endif
    publish_status(false);
    if(xTaskCreate(diagnostics_task,"hmi_diag",6144,NULL,tskIDLE_PRIORITY+1,NULL)!=pdPASS){
        fault(HMI_DIAG_SYSTEM,HMI_DIAG_ERR_TASK,HMI_DIAG_ERROR);
        status.system=HMI_COMPONENT_DEGRADED;
        publish_performance(false);
        (void)diagnostics_publish_status(diag,&status);
        hmi_dtc_history_tick(core,0,save_dtc_history);
        ESP_LOGW("hmi","Diagnostics task unavailable; initial snapshot only");
    }
    (void)hmi_dcore_checkpoint(core,HMI_DID_SYS_STARTUP_COMPLETE);
    /* ESP-IDF reports the minimum unused stack in bytes. Sample the startup
       task after its synchronous UI and service initialization has returned. */
    ESP_LOGI("hmi","Startup stack: main minimum unused=%lu bytes of %u",
        (unsigned long)uxTaskGetStackHighWaterMark(NULL),
        (unsigned)CONFIG_ESP_MAIN_TASK_STACK_SIZE);
}
