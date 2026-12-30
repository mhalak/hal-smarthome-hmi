/* Synthetic clock, storage and readings. Run the actual Energy timer callback. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "energy_live.h"
#include "energy_overview.h"
#include "energy_events.h"
#include "energy_gmr.h"
#include "hmi_timeline.h"

#define BOOT_UTC_MS UINT64_C(1800000000000)
#define SLOT ENERGY_HISTORY_SLOT_MS
static uint64_t now;
static unsigned loads,saves;
static unsigned advances,rebases;
uint64_t hmi_timeline_begin(void){return now*1000;}
void hmi_timeline_span(hmi_event_kind_t kind,uint64_t start,uint32_t a,uint32_t b)
{
    assert(start==now*1000);
    if(kind==HMI_EVT_REBASE){
        assert(!rebases && advances==now/SLOT);
        rebases++;
    }else{
        assert(kind==HMI_EVT_SLOT && a>0 && b==rebases);
        advances+=a;
    }
}
static uint8_t record[ENERGY_HISTORY_RECORD_BYTES+EVENT_BYTES];
static energy_display_data_t input,display;
static void (*sample)(lv_timer_t *);
struct lv_timer { int unused; };
static lv_timer_t timer;

lv_timer_t *lv_timer_create(void (*callback)(lv_timer_t *),uint32_t period,void *arg)
{
    assert(period==1000 && !arg);
    sample=callback;
    return &timer;
}
gmr_t *gmr_global(void){return NULL;}
void energy_gmr_read(gmr_t *g,uint64_t time,energy_display_data_t *out)
{
    (void)g;
    assert(time==now);
    *out=input;
}
bool energy_overview_on_screen(void){return true;}
void energy_overview_animate(bool enable){(void)enable;}
void energy_overview_render(const energy_display_data_t *d){display=*d;}

static bool monotonic(uint64_t *out){*out=now;return true;}
static bool utc(void *ctx,int64_t *out)
{
    (void)ctx;
    *out=(int64_t)(BOOT_UTC_MS+now);
    return now>=74000;
}
static product_history_load_t load(void *ctx,uint8_t *out,size_t cap,size_t *size)
{
    (void)ctx;
    if(++loads==1)return PRODUCT_HISTORY_PENDING;
    assert(cap>=sizeof record);
    memcpy(out,record,sizeof record);
    *size=sizeof record;
    return PRODUCT_HISTORY_LOADED;
}
static void save(void *ctx,const uint8_t *data,size_t size)
{
    (void)ctx;
    assert(size==sizeof record);
    memcpy(record,data,size);
    saves++;
}

int main(int argc,char **argv)
{
    assert(argc==3);
    const bool stale=!strcmp(argv[2],"stale");
    assert(stale || !strcmp(argv[2],"zero"));
    const uint64_t sync=strtoull(argv[1],NULL,10),elapsed=sync/SLOT;
    /* Older checkpoint, including a fault still open at power loss. */
    const uint64_t checkpoint=BOOT_UTC_MS-3*SLOT;
    energy_history_t old={0};
    input.grid=(energy_display_reading_t){ENERGY_DISPLAY_VALID,1200};
    energy_history_add(&old,checkpoint,&input);
    assert(energy_history_encode(&old,record,sizeof record)==ENERGY_HISTORY_RECORD_BYTES);
    const uint32_t cut=(uint32_t)(checkpoint/1000);
    const energy_events_t events={.rows={{cut-60,0,1,ENERGY_DISPLAY_STALE,0}},.count=1};
    energy_events_save(&events,cut,record+ENERGY_HISTORY_RECORD_BYTES);

    /* A hidden page samples through clock acquisition and a pending read. */
    const product_energy_history_port_t port={NULL,utc,load,save};
    energy_live_bind_history(&port);
    now=73000;
    input.grid=(energy_display_reading_t){ENERGY_DISPLAY_VALID,-600};
    input.phase_current[0]=(energy_display_reading_t){ENERGY_DISPLAY_VALID,3};
    energy_live_start(monotonic);
    assert(!loads && sample);
    now=74000;
    sample(&timer);
    assert(loads==1 && !saves);
    now=sync;
    input.grid=input.phase_current[0]=stale
        ? (energy_display_reading_t){ENERGY_DISPLAY_STALE,999}
        : (energy_display_reading_t){ENERGY_DISPLAY_VALID,0};
    sample(&timer);
    energy_live_next_span();
    energy_live_select(true);
    assert(loads==2 && !saves && display.event_utc && display.history_span==ENERGY_SPAN_1H);
    assert(rebases==1 && advances==elapsed);
    assert(display.history_count==ENERGY_CHART_POINTS);
    const energy_display_hour_t *last=&display.history[ENERGY_CHART_POINTS-1];
    /* Before a rollover the two boot samples still contribute to the mean.
     * After one, neither the new zero nor a gap may inherit their values. */
    if(stale && elapsed){
        assert(last->grid.state==ENERGY_DISPLAY_MISSING);
        assert(last->phase[0].state==ENERGY_DISPLAY_MISSING);
    }else{
        assert(energy_display_valid(last->grid) && energy_display_valid(last->phase[0]));
        if(elapsed){
            assert(last->grid.watts==0 && last->phase[0].watts==0);
        }else{
            assert(last->grid.watts==(stale?-600:-400));
            assert(last->phase[0].watts==(stale?3:2));
        }
    }
    if(elapsed && elapsed<ENERGY_CHART_POINTS){
        assert(energy_display_valid((last-elapsed)->grid) && (last-elapsed)->grid.watts==-600);
        assert(energy_display_valid((last-elapsed)->phase[0]) && (last-elapsed)->phase[0].watts==3);
    }
    if(elapsed+3<ENERGY_CHART_POINTS)
        assert(energy_display_valid((last-elapsed-3)->grid) && (last-elapsed-3)->grid.watts==1200);
    const size_t saved_events=(BOOT_UTC_MS+sync)/1000-cut<=86400?1:0;
    assert(display.events->count==saved_events+(stale?2u:0u));
    if(saved_events){
        assert(display.events->rows[0].end==cut && !display.events->rows[0].recovered);
    }
    for(size_t i=saved_events;i<display.events->count;i++){
        const energy_event_t event=display.events->rows[i];
        assert(event.start==(BOOT_UTC_MS+sync)/1000 && !event.end);
        assert(event.status==ENERGY_DISPLAY_STALE && !event.recovered);
    }
    for(size_t age=1;age<ENERGY_CHART_POINTS;age++){
        if(age!=elapsed && age!=elapsed+3)assert(!energy_display_valid((last-age)->grid));
        if(age!=elapsed)assert(!energy_display_valid((last-age)->phase[0]));
    }
    now=sync+ENERGY_HISTORY_SAVE_MS-1;
    sample(&timer);
    assert(!saves);
    now++;
    sample(&timer);
    assert(saves==1 && loads==2);
    assert(rebases==1 && advances==now/SLOT);
    return 0;
}
