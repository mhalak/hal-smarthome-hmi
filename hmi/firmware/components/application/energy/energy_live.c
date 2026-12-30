#include "energy_live.h"
#include "energy_visibility.h"
#include "energy_gmr.h"
#include "energy_history.h"
#include "energy_events.h"
#include "energy_overview.h"
#include "energy_overview_model.h"
#include "sdkconfig.h"
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
#include "hmi_timeline.h"
#endif
#include "gui_perf.h"   /* after sdkconfig.h: the macros depend on CONFIG_HMI_UI_PERF_COUNTERS */
#include "lvgl.h"
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
#include "energy_gmr_bench.h"
#else
#include "energy_hold.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#endif

enum { ENERGY_LIVE_PERIOD_MS=1000 };
static lv_timer_t *timer;
static energy_clock_fn clock_ms;
static gmr_t *registry;
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
typedef struct {
    energy_history_t samples;
    energy_display_hour_t view[ENERGY_CHART_POINTS];
    energy_history_view_cache_t view_cache;     /* describes what `view` holds (#121) */
    energy_events_t events;
    uint8_t record[ENERGY_HISTORY_RECORD_BYTES+EVENT_BYTES];
} energy_chart_storage_t;

/* Presentation survives failure to allocate optional history storage. */
#ifdef ESP_PLATFORM
#include "esp_attr.h"
static EXT_RAM_BSS_ATTR energy_hold_t display_hold;
#else
static energy_hold_t display_hold;
#endif
static energy_chart_storage_t *chart;
static energy_history_span_t history_span=ENERGY_SPAN_24H;
static const product_energy_history_port_t *history_port;
static energy_history_clock_t history_clock;

/* Once trusted UTC is known and the saved record has been read: move the
 * history onto UTC slots and merge the saved record into its gaps. Until then
 * the chart records on the boot clock, in RAM only. */
static void history_use_utc(uint64_t now)
{
    const product_energy_history_port_t *port=history_port;
    if(history_clock.utc||!port||!port->utc_ms)return;
    int64_t utc;
    if(!port->utc_ms(port->context,&utc))return;
    size_t size=0;
    const product_history_load_t loaded=port->load?
        port->load(port->context,chart->record,sizeof chart->record,&size):PRODUCT_HISTORY_NONE;
    if(loaded==PRODUCT_HISTORY_PENDING)return;
    if(!energy_history_clock_use_utc(&history_clock,now,utc))return;
    energy_history_rebase(&chart->samples,energy_history_clock_now(&history_clock,now)/ENERGY_HISTORY_SLOT_MS);
    energy_events_shift(&chart->events,history_clock.offset_ms/1000);
    const bool trailer=size==sizeof chart->record;
    const bool restored=loaded==PRODUCT_HISTORY_LOADED&&
        energy_history_restore(&chart->samples,chart->record,trailer?ENERGY_HISTORY_RECORD_BYTES:size);
    if(restored&&trailer)
        energy_events_load(&chart->events,energy_history_clock_now(&history_clock,now)/1000,
                           chart->record+ENERGY_HISTORY_RECORD_BYTES);
    ESP_LOGI("energy_live","Chart history on UTC; saved record %s",
             restored?"restored":loaded==PRODUCT_HISTORY_LOADED?"refused":"absent");
}

static void history_save(uint64_t now)
{
    const product_energy_history_port_t *port=history_port;
    if(!port||!port->save||!energy_history_save_due(&history_clock,now))return;
    size_t size=0;
    GUI_PERF_TIMED(GUI_PERF_SPAN_HISTORY_ENCODE,size=energy_history_encode(&chart->samples,chart->record,sizeof chart->record));
    if(size){
        energy_events_save(&chart->events,energy_history_clock_now(&history_clock,now)/1000,chart->record+size);
        port->save(port->context,chart->record,size+EVENT_BYTES);
    }
}
#endif
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
static unsigned scenario;
static bool simulator_ready,simulator_prepared;
#endif

static bool selected;
static unsigned warning;
unsigned energy_live_warning(void){return warning;}

static void update(bool periodic)
{
    const energy_update_t plan=energy_update_plan(periodic,selected,energy_overview_on_screen());
    if(!plan.sample&&!plan.present)return;
    energy_display_data_t d;
    uint64_t now=0;
    const bool time_ok=clock_ms&&clock_ms(&now);
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    if(!time_ok||!simulator_ready||energy_gmr_bench_case(registry,scenario,now,&d)!=GMR_OK){
        GUI_PERF_TIMED(GUI_PERF_SPAN_GMR_READ,energy_gmr_read(NULL,0,&d));
        d.simulated=true;
    }
#else
    GUI_PERF_TIMED(GUI_PERF_SPAN_GMR_READ,energy_gmr_read(time_ok?registry:NULL,now,&d));
    if(chart && plan.sample && time_ok){
        /* Advance elapsed boot-clock slots before anchoring the current sample to UTC. */
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
        const uint64_t before=chart->samples.slot,start=hmi_timeline_begin();
        const bool started=chart->samples.started,anchored=history_clock.utc;
#endif
        GUI_PERF_TIMED(GUI_PERF_SPAN_HISTORY_ADD,energy_history_add(&chart->samples,energy_history_clock_now(&history_clock,now),&d));
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
        if(started && chart->samples.slot>before)
            hmi_timeline_span(HMI_EVT_SLOT,start,(uint32_t)(chart->samples.slot-before),anchored);
        const uint64_t sync_start=anchored?0:hmi_timeline_begin();
#endif
        history_use_utc(now);
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
        if(!anchored && history_clock.utc)hmi_timeline_span(HMI_EVT_REBASE,sync_start,0,0);
#endif
    }
    /* History above consumes only authoritative data. Apply the hold even
     * off screen so returning to Energy never restarts the age clock. */
    warning=energy_hold_apply(&display_hold,&d,now);
    if(chart){
        if(plan.sample&&time_ok){
            energy_events_sample(&chart->events,energy_history_clock_now(&history_clock,now)/1000,&d);
            history_save(now);
        }
        if(!plan.present)return;
        GUI_PERF_TIMED(GUI_PERF_SPAN_HISTORY_VIEW,d.history_count=energy_history_view_cached(&chart->samples,&chart->view_cache,history_span,chart->view));
        d.events=&chart->events;
        d.event_now=energy_history_clock_now(&history_clock,now)/1000;
        d.event_utc=history_clock.utc;
        d.history=d.history_count?chart->view:NULL;
        d.history_weights=d.history_count?chart->view_cache.weights:NULL;
    }
    d.history_span=history_span;
#endif
    if(!plan.present)return;
    GUI_PERF_TIMED(GUI_PERF_SPAN_UI_APPLY,energy_overview_render(&d));
}
static void refresh(lv_timer_t *t)
{
    (void)t;
    update(true);
}

void energy_live_select(bool visible)
{
    selected=visible;
    energy_overview_animate(visible);
    if(timer&&visible)update(false);
}

bool energy_live_prepare_bench(void)
{
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    if(!simulator_prepared){
        simulator_prepared=true;
        simulator_ready=energy_gmr_bench_register(gmr_global())==GMR_OK;
    }
    return simulator_ready;
#else
    return false;
#endif
}
void energy_live_start(energy_clock_fn clock)
{
    if(timer)return;
    energy_overview_animate(false);
    clock_ms=clock;
    registry=gmr_global();
    timer=lv_timer_create(refresh,ENERGY_LIVE_PERIOD_MS,NULL);
    if(!timer)return;
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    /* Keep internal RAM available for Wi-Fi. Readings still work without history. */
    chart=heap_caps_calloc(1,sizeof *chart,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!chart)ESP_LOGW("energy_live","Chart history unavailable: PSRAM allocation failed");
#endif
    refresh(timer);
}
void energy_live_bind_history(const product_energy_history_port_t *port)
{
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    (void)port;
#else
    history_port=port;
#endif
}
void energy_live_next_case(void)
{
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    scenario=(scenario+1)%4;
    energy_live_refresh();
#endif
}
void energy_live_refresh(void)
{
    if(timer)update(false);
}
void energy_live_next_span(void)
{
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    history_span=energy_span_next(history_span);
    if(timer)update(false);
#endif
}
