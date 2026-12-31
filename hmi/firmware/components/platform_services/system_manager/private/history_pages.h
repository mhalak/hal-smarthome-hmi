#pragma once
/* Private to the single history writer. The application owns the record layout.
 * All storage operations and comparisons run outside the UI lock. */
#include "hmi_storage_port.h"
#include <stdbool.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
#include "hmi_timeline.h"
#endif

enum {
    HISTORY_RECORD_CAP=24*1024,
    HISTORY_PAGE_BYTES=256,
    HISTORY_BANK_BYTES=HISTORY_RECORD_CAP/HISTORY_PAGE_BYTES/8,
    /* HPG1, record size, legacy tag, record tag, bank bits, index tag */
    HISTORY_INDEX_BYTES=16+HISTORY_BANK_BYTES+4
};
typedef struct { uint8_t bytes[HISTORY_INDEX_BYTES]; } history_index_t;

/* FNV-1a identifies the exact encoded snapshot for rollback/mixed-page checks.
 * The application independently validates its CRC-protected record and trailer. */
static inline uint32_t history_tag(const uint8_t *data,size_t size)
{
    uint32_t tag=2166136261u;
    for(size_t i=0;i<size;i++)tag=(tag^data[i])*16777619u;
    return tag;
}
static inline uint32_t history_u32(const uint8_t *p)
{
    return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static inline void history_set_u32(uint8_t *p,uint32_t v)
{
    for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));
}
static inline void history_page_key(char key[4],const history_index_t *idx,size_t page)
{
    const bool bank=(idx->bytes[16+page/8]&(1u<<(page%8)))!=0;
    key[0]=bank?'b':'a';
    key[1]=(char)('0'+page/10);
    key[2]=(char)('0'+page%10);
    key[3]='\0';
}
static inline hmi_storage_result_t history_index_read(const hmi_storage_port_t *port,
                                                      history_index_t *idx)
{
    size_t n=0;
    hmi_storage_result_t r=hmi_storage_read(port,"energy","chart_idx",idx->bytes,sizeof idx->bytes,&n);
    if(r==HMI_STORAGE_BUFFER_TOO_SMALL)return HMI_STORAGE_BAD_RECORD;
    if(r!=HMI_STORAGE_OK)return r;
    if(n!=sizeof idx->bytes||memcmp(idx->bytes,"HPG1",4)||
       history_u32(idx->bytes+n-4)!=history_tag(idx->bytes,n-4)||
       !history_u32(idx->bytes+4)||history_u32(idx->bytes+4)>HISTORY_RECORD_CAP)
        return HMI_STORAGE_BAD_RECORD;
    return HMI_STORAGE_OK;
}

static inline hmi_storage_result_t history_pages_load(const hmi_storage_port_t *port,
        uint8_t *out,size_t cap,size_t *size,uint32_t *legacy)
{
    /* Keep chart intact for rollback. If old firmware has since replaced it,
     * ignore pages based on the previous legacy record. */
    size_t old_size=0;
    hmi_storage_result_t old=hmi_storage_read(port,"energy","chart",out,cap,&old_size);
    if(old==HMI_STORAGE_BUFFER_TOO_SMALL&&old_size>HISTORY_RECORD_CAP)old=HMI_STORAGE_BAD_RECORD;
    if(old!=HMI_STORAGE_OK&&old!=HMI_STORAGE_NOT_FOUND&&old!=HMI_STORAGE_BAD_RECORD)return old;
    *legacy=history_tag(out,old==HMI_STORAGE_OK?old_size:0);
    history_index_t idx;
    hmi_storage_result_t r=history_index_read(port,&idx);
    if(r==HMI_STORAGE_NOT_FOUND){
        if(old==HMI_STORAGE_OK)*size=old_size;
        return old;
    }
    if(r!=HMI_STORAGE_OK)return r;
    /* A missing or malformed rollback key cannot supersede committed pages.
     * Keep its previous tag in case the same legacy record becomes readable. */
    const uint32_t previous=history_u32(idx.bytes+8);
    if(old==HMI_STORAGE_OK&&previous!=*legacy){
        *size=old_size;
        return old;
    }
    *legacy=previous;
    const size_t total=history_u32(idx.bytes+4);
    if(total>cap)return HMI_STORAGE_BUFFER_TOO_SMALL;
    for(size_t pos=0;pos<total;pos+=HISTORY_PAGE_BYTES){
        char key[4];
        history_page_key(key,&idx,pos/HISTORY_PAGE_BYTES);
        size_t n=0;
        const size_t len=total-pos<HISTORY_PAGE_BYTES?total-pos:HISTORY_PAGE_BYTES;
        r=hmi_storage_read(port,"energy",key,out+pos,len,&n);
        if(r==HMI_STORAGE_UNAVAILABLE)return r;
        if(r!=HMI_STORAGE_OK||n!=len)return HMI_STORAGE_BAD_RECORD;
    }
    if(history_tag(out,total)!=history_u32(idx.bytes+12))return HMI_STORAGE_BAD_RECORD;
    *size=total;
    return HMI_STORAGE_OK;
}

static inline hmi_storage_result_t history_pages_write(const hmi_storage_port_t *port,
        const uint8_t *data,size_t size,uint32_t legacy,void (*yield_page)(void))
{
    if(!size||size>HISTORY_RECORD_CAP)return HMI_STORAGE_BAD_ARGUMENT;
    /* Re-read on every attempt. A previous COMMIT_UNKNOWN may have published
     * the index. Never write into a bank referenced by that index. */
    history_index_t idx;
    hmi_storage_result_t r=history_index_read(port,&idx);
    /* A damaged index cannot identify any usable snapshot. Only in this case
     * or on first save, rebuild every page. Never do so on a transient error. */
    if(r==HMI_STORAGE_NOT_FOUND||r==HMI_STORAGE_BAD_RECORD){
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
        hmi_timeline_history_rebuild();
#endif
        memset(&idx,0,sizeof idx);
    }else if(r!=HMI_STORAGE_OK)return r;
    const size_t previous=history_u32(idx.bytes+4);
    bool dirty=previous!=size||history_u32(idx.bytes+8)!=legacy;
    for(size_t pos=0;pos<size;pos+=HISTORY_PAGE_BYTES){
        char key[4];
        const size_t page=pos/HISTORY_PAGE_BYTES;
        const size_t len=size-pos<HISTORY_PAGE_BYTES?size-pos:HISTORY_PAGE_BYTES;
        if(pos<previous){
            uint8_t scratch[HISTORY_PAGE_BYTES];
            size_t n=0;
            history_page_key(key,&idx,page);
            r=hmi_storage_read(port,"energy",key,scratch,sizeof scratch,&n);
            if(r==HMI_STORAGE_UNAVAILABLE)return r;
            if(r==HMI_STORAGE_OK&&n==len&&!memcmp(scratch,data+pos,len))continue;
        }
        idx.bytes[16+page/8]^=(uint8_t)(1u<<(page%8));
        history_page_key(key,&idx,page);
        r=hmi_storage_commit(port,"energy",key,data+pos,len);
        if(r!=HMI_STORAGE_OK)return r;
        dirty=true;
        if(yield_page)yield_page();
    }
    const uint32_t tag=history_tag(data,size);
    if(!dirty&&history_u32(idx.bytes+12)==tag)return HMI_STORAGE_OK;
    memcpy(idx.bytes,"HPG1",4);
    history_set_u32(idx.bytes+4,(uint32_t)size);
    history_set_u32(idx.bytes+8,legacy);
    history_set_u32(idx.bytes+12,tag);
    history_set_u32(idx.bytes+sizeof idx.bytes-4,history_tag(idx.bytes,sizeof idx.bytes-4));
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
    hmi_timeline_history_index();
#endif
    return hmi_storage_commit(port,"energy","chart_idx",idx.bytes,sizeof idx.bytes);
}

static inline hmi_storage_result_t history_pages_save(const hmi_storage_port_t *port,
        const uint8_t *data,size_t size,uint32_t legacy,void (*yield_page)(void))
{
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
    hmi_timeline_history_begin();
#endif
    const hmi_storage_result_t result=history_pages_write(port,data,size,legacy,yield_page);
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
    hmi_timeline_history_end(result);
#endif
    return result;
}
