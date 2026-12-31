#include "hmi_timeline.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

/* Protect only the fixed-size copy and indices. No printing or allocation
 * here. Keep space for scan faults even if every refresh is slow. */
enum { CAPACITY=32, RGB_RESERVE=8 };
static DRAM_ATTR portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
static DRAM_ATTR hmi_event_t queue[CAPACITY];
static DRAM_ATTR uint32_t head,tail,lost,contended;
static DRAM_ATTR const char *page;
static DRAM_ATTR bool capture_refresh;
static DRAM_ATTR uint64_t last_rgb;

/* Only the history worker produces history spans. Bound routine details even
 * when every write slows a refresh. Keep the existing ISR path unchanged. */
enum { PAGE_DETAILS=5, SLOW_DETAILS=4, REFRESH_DETAILS=6, SLOW_WRITE_US=10000 };
static hmi_history_cycle_t cycle,completed;
static bool saving,pending;
static uint32_t slow_details,refreshes;

static uint32_t dropped_locked(void)
{
    return lost+__atomic_load_n(&contended,__ATOMIC_RELAXED);
}

void hmi_timeline_history_begin(void)
{
    portENTER_CRITICAL(&mux);
    cycle=(hmi_history_cycle_t){.id=cycle.id+1,.retry=cycle.result!=0,
                               .us=esp_timer_get_time(),.dropped=dropped_locked()};
    slow_details=refreshes=0;
    saving=true;
    portEXIT_CRITICAL(&mux);
}

void hmi_timeline_history_rebuild(void)
{
    portENTER_CRITICAL(&mux);
    cycle.init=true;
    portEXIT_CRITICAL(&mux);
}

void hmi_timeline_history_index(void)
{
    portENTER_CRITICAL(&mux);
    cycle.index=2;
    portEXIT_CRITICAL(&mux);
}

void hmi_timeline_history_end(uint32_t result)
{
    portENTER_CRITICAL(&mux);
    saving=false;
    const uint64_t now=esp_timer_get_time();
    cycle.dur_us=now>=cycle.us?now-cycle.us:0;
    cycle.us=now;
    cycle.result=result;
    if(cycle.index && !result)cycle.index=1;
    if(pending)lost++; /* previous checkpoint still unread */
    cycle.dropped=dropped_locked()-cycle.dropped;
    completed=cycle;
    pending=true;
    portEXIT_CRITICAL(&mux);
}

bool hmi_timeline_history_pop(hmi_history_cycle_t *out)
{
    portENTER_CRITICAL(&mux);
    const bool ready=pending;
    if(ready){*out=completed;pending=false;}
    portEXIT_CRITICAL(&mux);
    return ready;
}

static inline __attribute__((always_inline)) void push(hmi_event_kind_t kind,uint64_t now,
    uint32_t seq,uint32_t duration,uint32_t a,uint32_t b)
{
    if(head-tail>=(kind==HMI_EVT_RGB?CAPACITY:CAPACITY-RGB_RESERVE)){
        lost++;
        return;
    }
    hmi_event_t *e=&queue[head%CAPACITY];
    e->us=now;
    e->id=++head;
    e->page=page;
    e->kind=kind;
    e->seq=seq;
    e->dur_us=duration;
    e->a=a;
    e->b=b;
    capture_refresh=kind!=HMI_EVT_REFRESH;
}

void IRAM_ATTR hmi_timeline_rgb(uint32_t seq,unsigned count,unsigned expected)
{
    if(!portTRY_ENTER_CRITICAL_ISR(&mux,portMUX_TRY_LOCK)){
        /* The panel ISR is the only writer of this counter. */
        const uint32_t n=__atomic_load_n(&contended,__ATOMIC_RELAXED);
        __atomic_store_n(&contended,n+1,__ATOMIC_RELAXED);
        return;
    }
    last_rgb=esp_timer_get_time();
    push(HMI_EVT_RGB,last_rgb,seq,0,count,expected);
    portEXIT_CRITICAL_ISR(&mux);
}

void hmi_timeline_page(const char *name)
{
    portENTER_CRITICAL(&mux);
    if(page!=name){
        page=name;
        push(HMI_EVT_PAGE,esp_timer_get_time(),0,0,0,0);
    }
    portEXIT_CRITICAL(&mux);
}

uint64_t hmi_timeline_begin(void){return esp_timer_get_time();}

void hmi_timeline_span(hmi_event_kind_t kind,uint64_t start_us,uint32_t a,uint32_t b)
{
    portENTER_CRITICAL(&mux);
    const uint64_t now=esp_timer_get_time();
    const uint64_t elapsed=now>=start_us?now-start_us:0;
    const uint32_t duration=elapsed>UINT32_MAX?UINT32_MAX:(uint32_t)elapsed;
    if(saving && kind==HMI_EVT_HISTORY){
        if(!cycle.index)cycle.pages++;
        cycle.bytes+=a;
        cycle.write_us+=elapsed;
        if(duration>cycle.max_us)cycle.max_us=duration;
        const bool slow=elapsed>=SLOW_WRITE_US;
        if(slow)cycle.slow++;
        /* Failed attempts, the index and RGB overlaps have priority over sampling. */
        const bool keep=!b || cycle.index || (last_rgb && last_rgb>=start_us)
            || (!cycle.init && cycle.pages<=PAGE_DETAILS);
        if(keep || (slow && slow_details<SLOW_DETAILS)){
            if(!keep)slow_details++;
            push(kind,now,cycle.id,duration,a,b);
        }else cycle.omitted++;
        portEXIT_CRITICAL(&mux);
        return;
    }
    /* A chart transition can paint on every animation tick. Sample cheap
     * paints once per second, keeping long ones and those crossing a fault. */
    static uint64_t last_paint;
    if(kind!=HMI_EVT_PAINT || !last_paint || now-last_paint>=1000000 ||
       elapsed>=10000 || (last_rgb && last_rgb>=start_us)){
        if(kind==HMI_EVT_PAINT)last_paint=now;
        push(kind,now,0,duration,a,b);
    }
    portEXIT_CRITICAL(&mux);
}

void hmi_timeline_refresh(uint64_t end_us,uint32_t duration_us,uint32_t frame,bool slow,uint32_t render_us)
{
    portENTER_CRITICAL(&mux);
    if(saving){
        if(slow)cycle.slow_refresh++;
        if(duration_us>cycle.max_refresh_us)cycle.max_refresh_us=duration_us;
    }
    if(slow||capture_refresh){
        if(saving && refreshes>=REFRESH_DETAILS){
            cycle.refresh_omitted++;
            capture_refresh=false;
        }else{
            if(saving)refreshes++;
            push(HMI_EVT_REFRESH,end_us,frame,duration_us,slow,render_us);
        }
    }
    portEXIT_CRITICAL(&mux);
}

bool hmi_timeline_pop(hmi_event_t *event)
{
    portENTER_CRITICAL(&mux);
    const bool ready=tail!=head;
    if(ready)*event=queue[tail++%CAPACITY];
    portEXIT_CRITICAL(&mux);
    return ready;
}

uint32_t hmi_timeline_dropped(void)
{
    portENTER_CRITICAL(&mux);
    const uint32_t n=dropped_locked();
    portEXIT_CRITICAL(&mux);
    return n;
}
