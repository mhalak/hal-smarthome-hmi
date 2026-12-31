/* Exercise the actual page loop and FIFO with a deterministic NVS backend. */
#include "history_pages.h"
#include "hmi_timeline.h"
#include <assert.h>
#include <stdio.h>

int busy;
static uint64_t now=4300000000ULL, drain_at=4301000000ULL;
int64_t esp_timer_get_time(void){return (int64_t)now;}
enum { SIZE=22718 };
static uint8_t input[SIZE], saved[SIZE], index_bytes[HISTORY_INDEX_BYTES];
static unsigned writes, events, rgb, details, cycle_id=1;
static bool indexed, fail_index, fail_page, unavailable, all_slow;

static void drain(unsigned limit)
{
    hmi_event_t e;
    while(limit-- && hmi_timeline_pop(&e)){
        assert(e.id==++events);
        if(e.kind==HMI_EVT_RGB)rgb++;
        if(e.kind==HMI_EVT_HISTORY){
            assert(e.seq==cycle_id);
            details++;
        }
    }
}
static void pause_page(void)
{
    now+=35000;
    if(now>=drain_at){drain(8);drain_at+=1000000;}
}
static size_t offset(const char *key)
{
    return ((key[1]-'0')*10u+key[2]-'0')*HISTORY_PAGE_BYTES;
}
static hmi_storage_result_t get(void *ctx,const char *ns,const char *key,uint8_t *out,size_t cap,size_t *len)
{
    (void)ctx;
    assert(!strcmp(ns,"energy"));
    if(unavailable)return HMI_STORAGE_UNAVAILABLE;
    if(!indexed)return HMI_STORAGE_NOT_FOUND;
    if(!strcmp(key,"chart_idx")){
        *len=sizeof index_bytes;
        memcpy(out,index_bytes,*len);
    }else{
        const size_t pos=offset(key);
        *len=SIZE-pos<cap?SIZE-pos:cap;
        memcpy(out,saved+pos,*len);
    }
    return HMI_STORAGE_OK;
}
static hmi_storage_result_t put(void *ctx,const char *ns,const char *key,const uint8_t *data,size_t n)
{
    (void)ctx;
    assert(!strcmp(ns,"energy"));
    const bool index=!strcmp(key,"chart_idx");
    const bool fail=index?fail_index:fail_page;
    const uint64_t start=now;
    writes++;
    if(writes==10 || writes==40 || writes==70)hmi_timeline_rgb(writes,23,24);
    if(all_slow && !index && offset(key)==256*75)hmi_timeline_rgb(writes,23,24);
    now+=all_slow || writes==25?18000:4000;
    hmi_timeline_span(HMI_EVT_HISTORY,start,n,!fail);
    hmi_timeline_refresh(now,40000,writes,true,3000);
    if(fail)return HMI_STORAGE_COMMIT_UNKNOWN;
    if(index){
        assert(n==sizeof index_bytes);
        memcpy(index_bytes,data,n);
        indexed=true;
    }else memcpy(saved+offset(key),data,n);
    return HMI_STORAGE_OK;
}
static const hmi_storage_port_t port={NULL,get,put};

static hmi_history_cycle_t save(hmi_storage_result_t expected)
{
    hmi_history_cycle_t s;
    cycle_id++;
    details=0;
    assert(history_pages_save(&port,input,SIZE,0,pause_page)==expected);
    assert(hmi_timeline_history_pop(&s) && !hmi_timeline_history_pop(&s));
    assert(s.id==cycle_id && s.us==now && s.result==(uint32_t)expected && !s.init);
    drain(32);
    return s;
}

int main(void)
{
    hmi_history_cycle_t s;
    assert(!hmi_timeline_history_pop(&s));
    const uint64_t start=now;
    assert(history_pages_save(&port,input,SIZE,0,pause_page)==HMI_STORAGE_OK);
    drain(32);
    printf("initial writes=%u events=%u details=%u rgb=%u dropped=%u\n",
           writes,events,details,rgb,(unsigned)hmi_timeline_dropped());
    fflush(stdout);
    assert(writes==90 && rgb==3 && !hmi_timeline_dropped());
    assert(hmi_timeline_history_pop(&s) && s.id==1 && s.init && !s.retry && s.index==1);
    assert(!s.result && !s.dropped && s.pages==89 && s.bytes==SIZE+HISTORY_INDEX_BYTES);
    assert(s.us==now && s.dur_us==now-start && s.dur_us==s.write_us+89*35000);
    assert(s.write_us==374000 && s.max_us==18000 && s.slow==1);
    assert(s.slow_refresh==90 && s.max_refresh_us==40000 && s.refresh_omitted==84);
    assert(details==5 && s.omitted==85);

    /* A steady checkpoint has full detail, including the final index. */
    for(unsigned i=0;i<5;i++)input[256*i]++;
    s=save(HMI_STORAGE_OK);
    assert(!s.retry && s.pages==5 && s.bytes==1312 && s.index==1 && s.write_us==24000);
    assert(details==6 && !s.omitted && !s.refresh_omitted && !s.dropped);
    s=save(HMI_STORAGE_OK);
    assert(!s.pages && !s.bytes && !s.index && !details && !s.write_us && !s.max_us);

    input[1]++;
    fail_page=true;
    s=save(HMI_STORAGE_COMMIT_UNKNOWN);
    assert(!s.retry && s.pages==1 && s.bytes==256 && !s.index && details==1);
    fail_page=false;
    fail_index=true;
    s=save(HMI_STORAGE_COMMIT_UNKNOWN);
    assert(s.retry && s.pages==1 && s.bytes==288 && s.index==2 && details==2);
    fail_index=false;
    unavailable=true;
    s=save(HMI_STORAGE_UNAVAILABLE);
    assert(s.retry && !s.pages && !s.bytes && !s.index && !details);
    unavailable=false;
    s=save(HMI_STORAGE_OK);
    assert(s.retry && s.index==1 && !s.dropped);
    s=save(HMI_STORAGE_OK);
    assert(!s.retry && !s.index && !s.dropped);

    /* A late RGB overlap still gets a span after the slow-write sample fills. */
    all_slow=true;
    memset(input,0x55,sizeof input);
    s=save(HMI_STORAGE_OK);
    assert(s.slow==90 && s.pages==89 && !s.dropped && rgb==4);
    assert(details==5+4+1+1 && s.omitted==90-details);
    all_slow=false;

    /* A full detail FIFO still allows a summary and the reserved RGB slots. */
    for(unsigned i=0;i<24;i++)hmi_timeline_span(HMI_EVT_UI,now,1,1);
    input[5]++;
    s=save(HMI_STORAGE_OK);
    assert(s.pages==1 && s.index==1 && s.bytes==288 && s.dropped==4 && !s.omitted);
    assert(hmi_timeline_dropped()==4);
    /* If the consumer misses a whole cycle, report the overwritten summary. */
    assert(history_pages_save(&port,input,SIZE,0,NULL)==HMI_STORAGE_OK);
    cycle_id++;
    s=save(HMI_STORAGE_OK);
    assert(s.dropped==1 && hmi_timeline_dropped()==5);
    return 0;
}
