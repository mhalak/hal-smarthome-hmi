#include "diagnostic_history.h"
#include <stdatomic.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define ARCHIVE_RAM EXT_RAM_BSS_ATTR
#else
#define ARCHIVE_RAM
#endif

/* DTC1, row count, then id/count and two (known, uptime ms, boot) stamps.
 * Neither arbitrary event contexts nor active flags survive reboot. */
static ARCHIVE_RAM hmi_dcore_dtc_t previous[HMI_DCORE_DTCS];
static ARCHIVE_RAM hmi_dcore_dtc_t scratch[HMI_DCORE_DTCS];
static size_t previous_count;
static bool writable,attempted;
static atomic_bool available;
static uint32_t last_attempt;
static ARCHIVE_RAM uint8_t encoded[HMI_DTC_RECORD_CAP];
static ARCHIVE_RAM uint8_t saved[HMI_DTC_RECORD_CAP];
static size_t saved_size;

static uint32_t checksum(const uint8_t *p,size_t n)
{
    uint32_t h=2166136261u;
    while(n--)h=(h^*p++)*16777619u;
    return h;
}

static void put(uint8_t *p,uint64_t value,unsigned n)
{
    for(unsigned i=0;i<n;i++,value>>=8)p[i]=(uint8_t)value;
}

static uint64_t get(const uint8_t *p,unsigned n)
{
    uint64_t value=0;
    while(n)value=(value<<8)|p[--n];
    return value;
}

static void encode_stamp(uint8_t *p,hmi_dcore_stamp_t s)
{
    p[0]=s.time_known;
    put(p+1,s.time_ms,8);
    put(p+9,s.boot_id,4);
}

static bool decode_stamp(const uint8_t *p,hmi_dcore_stamp_t *s)
{
    s->time_known=p[0]!=0;
    s->time_ms=get(p+1,8);
    s->boot_id=(uint32_t)get(p+9,4);
    return p[0]<=1 && s->boot_id && (s->time_known || !s->time_ms);
}

bool hmi_dtc_history_restore(const uint8_t *record,size_t size)
{
    previous_count=saved_size=0;
    attempted=writable=available=false;
    if(size){
        if(!record || size<9 || size>sizeof saved || memcmp(record,"DTC1",4) ||
           size!=9u+34u*record[4] || checksum(record,size-4)!=get(record+size-4,4))return false;
        for(unsigned i=0;i<record[4];i++){
            const uint8_t *p=record+5+34*i;
            hmi_dcore_dtc_t d={.id=(uint32_t)get(p,4),.count=(uint32_t)get(p+4,4)};
            if(!d.count || !hmi_dcore_id_valid(d.id) || hmi_dcore_id_kind(d.id)!=HMI_DCORE_DTC ||
               !decode_stamp(p+8,&d.first) || !decode_stamp(p+21,&d.last))return false;
            for(unsigned j=0;j<i;j++)if(previous[j].id==d.id)return false;
            previous[i]=d;
        }
        previous_count=record[4];
        memcpy(saved,record,size);
        saved_size=size;
    }
    writable=available=true;
    return true;
}

bool hmi_dtc_history_available(void){return available;}

size_t hmi_dtc_history_rows(hmi_dcore_t *core,hmi_dcore_dtc_t rows[HMI_DCORE_DTCS])
{
    size_t count=0;
    if(hmi_dcore_query_history(core,rows,HMI_DCORE_DTCS,&count)!=HMI_DCORE_OK)return 0;
    /* Current faults always win capacity. Merge against the original baseline
     * only, so GUI refreshes and failed write retries never double-count. */
    for(size_t i=0;i<previous_count;i++){
        const hmi_dcore_dtc_t *old=&previous[i];
        size_t j=0;
        while(j<count && rows[j].id!=old->id)j++;
        if(j<count){
            rows[j].first=old->first;
            rows[j].count=UINT32_MAX-rows[j].count<old->count?UINT32_MAX:rows[j].count+old->count;
        }else if(count<HMI_DCORE_DTCS)rows[count++]=*old;
    }
    return count;
}

void hmi_dtc_history_tick(hmi_dcore_t *core,uint32_t seconds,bool (*save)(const uint8_t *,size_t))
{
    if(!writable || !save || (attempted && seconds-last_attempt<60))return;
    const size_t count=hmi_dtc_history_rows(core,scratch);
    if(!count)return;
    memcpy(encoded,"DTC1",4);
    encoded[4]=(uint8_t)count;
    for(size_t i=0;i<count;i++){
        uint8_t *p=encoded+5+34*i;
        put(p,scratch[i].id,4);
        put(p+4,scratch[i].count,4);
        encode_stamp(p+8,scratch[i].first);
        encode_stamp(p+21,scratch[i].last);
    }
    const size_t size=9+34*count;
    put(encoded+size-4,checksum(encoded,size-4),4);
    if(saved_size==size && !memcmp(encoded,saved,size))return;
    attempted=true;
    last_attempt=seconds;
    available=save(encoded,size);
    if(available){
        memcpy(saved,encoded,size);
        saved_size=size;
    }
}
