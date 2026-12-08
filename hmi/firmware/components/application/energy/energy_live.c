#include "energy_live.h"
#include "energy_gmr.h"
#include "energy_history.h"
#include "energy_overview.h"
#include "sdkconfig.h"
#include "lvgl.h"
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
#include "energy_gmr_bench.h"
#endif

enum { ENERGY_LIVE_PERIOD_MS=1000 };
static lv_timer_t *timer;
static energy_clock_fn clock_ms;
static gmr_t *registry;
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
/* Live chart source: hourly averages recorded on the device since boot. */
static energy_history_t history;
static energy_display_hour_t history_view[ENERGY_HISTORY_HOURS];
#endif
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
static unsigned scenario;
static bool simulator_ready,simulator_prepared;
#endif

static void refresh(lv_timer_t *t)
{
    (void)t;
    energy_display_data_t d;
    uint64_t now=0;
    const bool time_ok=clock_ms&&clock_ms(&now);
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    if(!time_ok||!simulator_ready||energy_gmr_bench_case(registry,scenario,now,&d)!=GMR_OK){
        energy_gmr_read(NULL,0,&d);
        d.simulated=true;
    }
#else
    energy_gmr_read(time_ok?registry:NULL,now,&d);
    if(time_ok)energy_history_add(&history,now,&d);
    d.history_count=energy_history_view(&history,history_view);
    d.history=d.history_count?history_view:NULL;
#endif
    energy_overview_render(&d);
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
    clock_ms=clock;
    registry=gmr_global();
    timer=lv_timer_create(refresh,ENERGY_LIVE_PERIOD_MS,NULL);
    refresh(timer);
}
void energy_live_next_case(void)
{
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    scenario=(scenario+1)%4;
    refresh(timer);
#endif
}
