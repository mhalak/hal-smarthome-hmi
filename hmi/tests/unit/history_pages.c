/* Synthetic NVS. A failed operation may have persisted the requested value. */
#include "history_pages.h"
#include "energy_events.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { SIZE=ENERGY_HISTORY_RECORD_BYTES+EVENT_BYTES };
typedef struct { char key[16]; uint8_t bytes[512]; size_t size; } value_t;
static value_t kv[200],checkpoint[200];
static size_t used,writes,traffic,cut,pauses;
static void pause_write(void){pauses++;}
static bool after,unavailable,malformed_legacy;
static uint8_t old[SIZE],next[SIZE],got[SIZE],legacy[SIZE];
static size_t legacy_size;
static energy_history_t samples;
static energy_events_t events;

static value_t *find(const char *key)
{
    for(size_t i=0;i<used;i++)if(!strcmp(kv[i].key,key))return kv+i;
    return NULL;
}
static hmi_storage_result_t get(void *ctx,const char *ns,const char *key,uint8_t *out,size_t cap,size_t *n)
{
    (void)ctx;
    assert(!strcmp(ns,"energy"));
    if(unavailable)return HMI_STORAGE_UNAVAILABLE;
    const value_t *v=find(key);
    if(!strcmp(key,"chart")){
        if(malformed_legacy)return HMI_STORAGE_BAD_RECORD;
        if(!legacy_size)return HMI_STORAGE_NOT_FOUND;
        if(legacy_size>cap){*n=legacy_size;return HMI_STORAGE_BUFFER_TOO_SMALL;}
        assert(legacy_size<=sizeof legacy);
        memcpy(out,legacy,legacy_size);
        *n=legacy_size;
        return HMI_STORAGE_OK;
    }
    if(!v)return HMI_STORAGE_NOT_FOUND;
    *n=v->size;
    if(cap<v->size)return HMI_STORAGE_BUFFER_TOO_SMALL;
    memcpy(out,v->bytes,v->size);
    return HMI_STORAGE_OK;
}
static hmi_storage_result_t put(void *ctx,const char *ns,const char *key,const uint8_t *data,size_t n)
{
    (void)ctx;
    assert(!strcmp(ns,"energy")&&strcmp(key,"chart")&&n<=HISTORY_PAGE_BYTES);
    writes++;traffic+=n;
    if(writes==cut&&!after)return HMI_STORAGE_COMMIT_UNKNOWN;
    value_t *v=find(key);
    if(!v){
        assert(used<sizeof kv/sizeof *kv);
        v=kv+used++;
        strcpy(v->key,key);
    }
    memcpy(v->bytes,data,n);
    v->size=n;
    return writes==cut?HMI_STORAGE_COMMIT_UNKNOWN:HMI_STORAGE_OK;
}
static const hmi_storage_port_t port={NULL,get,put};

static void encode(uint8_t *out,uint64_t last)
{
    for(uint64_t i=samples.started?samples.slot+1:1;i<=last;i++){
        energy_display_data_t d={0};
        d.grid=(energy_display_reading_t){ENERGY_DISPLAY_VALID,(float)i};
        d.house=(energy_display_reading_t){ENERGY_DISPLAY_VALID,0};
        energy_history_add(&samples,i*ENERGY_HISTORY_SLOT_MS,&d);
    }
    assert(energy_history_encode(&samples,out,SIZE)==ENERGY_HISTORY_RECORD_BYTES);
    energy_events_save(&events,(uint32_t)(75*last),out+ENERGY_HISTORY_RECORD_BYTES);
}
static uint32_t base;
static void check(const uint8_t *expected)
{
    size_t n=0;
    memset(got,0x55,sizeof got);
    assert(history_pages_load(&port,got,sizeof got,&n,&base)==HMI_STORAGE_OK);
    assert(n==SIZE&&!memcmp(got,expected,SIZE));
}
int main(void)
{
    size_t n=0;
    assert(history_pages_load(&port,got,SIZE,&n,&base)==HMI_STORAGE_NOT_FOUND);
    malformed_legacy=true;
    assert(history_pages_load(&port,got,SIZE,&n,&base)==HMI_STORAGE_BAD_RECORD);
    malformed_legacy=false;
    encode(old,2300);
    assert(history_pages_save(&port,old,0,base,NULL)==HMI_STORAGE_BAD_ARGUMENT);
    assert(history_pages_save(&port,old,HISTORY_RECORD_CAP+1,base,NULL)==HMI_STORAGE_BAD_ARGUMENT);
    /* A failed migration has no index yet. No partially written page is visible. */
    cut=3;
    assert(history_pages_save(&port,old,SIZE,base,NULL)==HMI_STORAGE_COMMIT_UNKNOWN);
    assert(history_pages_load(&port,got,SIZE,&n,&base)==HMI_STORAGE_NOT_FOUND);
    cut=writes=0;
    assert(history_pages_save(&port,old,SIZE,base,pause_write)==HMI_STORAGE_OK);
    assert(pauses==writes-1);
    check(old);
    assert(history_pages_load(&port,got,SIZE-1,&n,&base)==HMI_STORAGE_BUFFER_TOO_SMALL);
    encode(next,2312);
    memcpy(checkpoint,kv,sizeof kv);
    const size_t count=used;
    traffic=writes=0;
    assert(history_pages_save(&port,next,SIZE,base,NULL)==HMI_STORAGE_OK);
    const size_t steps=writes;
    assert(steps>1&&traffic<=1280);
    printf("checkpoint payload: %zu / %u bytes (%zu commits)\n",traffic,(unsigned)SIZE,writes);
    check(next);
    /* Lose power before and after each write, including the final index. */
    for(int pass=0;pass<2;pass++){
        for(cut=1;cut<=steps;cut++){
            memcpy(kv,checkpoint,sizeof kv);used=count;
            after=pass!=0;writes=0;
            assert(history_pages_save(&port,next,SIZE,base,NULL)==HMI_STORAGE_COMMIT_UNKNOWN);
            check(after&&cut==steps?next:old);
            const size_t stop=cut;
            cut=0;
            assert(history_pages_save(&port,next,SIZE,base,NULL)==HMI_STORAGE_OK);
            check(next);
            cut=stop;
        }
    }
    cut=writes=0;
    assert(history_pages_save(&port,next,SIZE,base,NULL)==HMI_STORAGE_OK&&!writes);
    unavailable=true;
    assert(history_pages_load(&port,got,SIZE,&n,&base)==HMI_STORAGE_UNAVAILABLE);
    assert(history_pages_save(&port,next,SIZE,base,NULL)==HMI_STORAGE_UNAVAILABLE&&!writes);
    unavailable=false;
    /* A legacy firmware saved a different baseline. Its data takes priority. */
    legacy_size=SIZE;
    memcpy(legacy,old,SIZE);
    check(old);
    assert(history_pages_save(&port,next,SIZE,base,NULL)==HMI_STORAGE_OK);
    check(next);
    assert(!memcmp(old,legacy,SIZE));
    /* A damaged or missing rollback key must not hide a valid paged chart.
     * Preserve its fingerprint across another save and a later recovery. */
    const uint32_t previous_base=base;
    malformed_legacy=true;
    check(next);
    assert(base==previous_base);
    malformed_legacy=false;
    legacy_size=HISTORY_RECORD_CAP+1;
    check(next);
    legacy_size=0;
    check(next);
    assert(base==previous_base);
    encode(next,2313);
    assert(history_pages_save(&port,next,SIZE,base,NULL)==HMI_STORAGE_OK);
    legacy_size=SIZE;
    check(next);
    assert(history_pages_load(&port,got,SIZE-1,&n,&base)==HMI_STORAGE_BUFFER_TOO_SMALL);
    /* More than one full day, real trailer changes and wrap on both banks. */
    for(unsigned i=1;i<=104;i++){
        events.count=1;
        events.rows[0]=(energy_event_t){i,i+1,0,ENERGY_DISPLAY_STALE,1};
        encode(next,2312+i*12);
        traffic=0;
        assert(history_pages_save(&port,next,SIZE,base,NULL)==HMI_STORAGE_OK);
        assert(traffic<2048);
        check(next);
    }
    /* A busy period replaces every event, including the oldest full ring. */
    events.count=EVENT_CAP;
    for(unsigned i=0;i<EVENT_CAP;i++)
        events.rows[i]=(energy_event_t){i+1000,i+1001,i%6,ENERGY_DISPLAY_STALE,1};
    encode(next,2312+105*12);
    traffic=writes=0;
    assert(history_pages_save(&port,next,SIZE,base,NULL)==HMI_STORAGE_OK);
    assert(traffic<3072);
    printf("all events changed: %zu / %u bytes (%zu commits)\n",traffic,(unsigned)SIZE,writes);
    check(next);
    /* A rollback and a second upgrade. Both snapshots have valid embedded
     * CRC fields and the same length, but the legacy data changed. */
    encode(legacy,2312+106*12);
    check(legacy);
    assert(history_pages_save(&port,next,SIZE,base,NULL)==HMI_STORAGE_OK);
    check(next);
    /* Reject a truncated or corrupt active page. Repair on the next save. */
    value_t *idx=find("chart_idx");
    value_t *page=find((idx->bytes[16]&1)?"b00":"a00");
    page->size--;
    assert(history_pages_load(&port,got,SIZE,&n,&base)==HMI_STORAGE_BAD_RECORD);
    page->size++;
    page->bytes[0]^=1;
    assert(history_pages_load(&port,got,SIZE,&n,&base)==HMI_STORAGE_BAD_RECORD);
    assert(history_pages_save(&port,next,SIZE,base,NULL)==HMI_STORAGE_OK);
    check(next);
    /* A damaged index cannot permanently disable future checkpoints. */
    idx->bytes[17]^=1;
    assert(history_pages_load(&port,got,SIZE,&n,&base)==HMI_STORAGE_BAD_RECORD);
    assert(history_pages_save(&port,next,SIZE,base,NULL)==HMI_STORAGE_OK);
    check(next);
    return 0;
}
