#pragma once
#include "energy_history_record.h"

/* Seconds on the chart clock. Open intervals survive churn on other channels. */
enum { EVENT_CAP=192, EVENT_ROW_BYTES=10, EVENT_BYTES=8+EVENT_ROW_BYTES*EVENT_CAP,
       EVENT_WIDTH=720, EVENT_TAP_RADIUS=20 };
typedef struct {
    uint32_t start,end;
    uint8_t source,status,recovered;
} energy_event_t;
typedef struct energy_events {
    energy_event_t rows[EVENT_CAP];
    size_t count;
    bool phase_measured[3]; /* Current boot only, never restored from a checkpoint. */
} energy_events_t;

static inline void energy_events_append(energy_events_t *e,energy_event_t row)
{
    if(e->count==EVENT_CAP){
        size_t i=0;
        while(i<e->count&&!e->rows[i].end)i++;
        if(i==e->count)return;
        e->count--;
        memmove(e->rows+i,e->rows+i+1,(e->count-i)*sizeof row);
    }
    e->rows[e->count++]=row;
}

static inline void energy_events_sample(energy_events_t *e,uint32_t now,const energy_display_data_t *d)
{
    energy_display_state_t states[6]={d->pv.state,d->house.state,d->grid.state};
    /* A transport loss also marks omitted fields stale. Only a phase that
     * supplied current since its last omission can lose that measurement. */
    for(size_t p=0;p<3;p++){
        const energy_display_reading_t r=d->phase_current[p];
        energy_display_state_t s=r.state;
        if(s==ENERGY_DISPLAY_VALID && (!energy_display_valid(r)||r.watts<0))s=ENERGY_DISPLAY_INVALID;
        if(s==ENERGY_DISPLAY_VALID)e->phase_measured[p]=true;
        if(s==ENERGY_DISPLAY_MISSING)e->phase_measured[p]=false;
        if(s==ENERGY_DISPLAY_STALE && !e->phase_measured[p])s=ENERGY_DISPLAY_MISSING;
        states[3+p]=s;
    }
    bool ongoing[6]={false};
    for(size_t i=0;i<e->count;i++){
        energy_event_t *r=&e->rows[i];
        if(r->end)continue;
        const unsigned s=states[r->source];
        if(s==r->status)ongoing[r->source]=true;
        else{
            r->end=now?now:1;
            r->recovered=s==ENERGY_DISPLAY_VALID;
        }
    }
    for(unsigned i=0;i<6;i++)
        if(!ongoing[i]&&(states[i]==ENERGY_DISPLAY_STALE||states[i]==ENERGY_DISPLAY_INVALID))
            energy_events_append(e,(energy_event_t){now,0,i,states[i],0});
}

static inline void energy_events_shift(energy_events_t *e,uint32_t offset)
{
    for(size_t i=0;i<e->count;i++){
        e->rows[i].start+=offset;
        if(e->rows[i].end)e->rows[i].end+=offset;
    }
}

/* Optional fixed trailer v1. A checkpoint cannot assert continuity across reboot. */
static inline void energy_events_save(const energy_events_t *e,uint32_t now,uint8_t *buf)
{
    memset(buf,0,EVENT_BYTES);
    uint8_t *p=energy_history_put(buf,0x51010000u+e->count,4);
    for(size_t i=0;i<e->count;i++){
        const energy_event_t r=e->rows[i];
        p=energy_history_put(p,r.start,4);
        p=energy_history_put(p,r.end?r.end:now,4);
        *p++=r.source;
        *p++=r.status|(r.recovered?128:0);
    }
    energy_history_put(buf+EVENT_BYTES-4,energy_history_crc32(buf,EVENT_BYTES-4),4);
}

static inline void energy_events_load(energy_events_t *e,uint32_t now,const uint8_t *buf)
{
    const uint8_t *rows=buf,*crc=buf+EVENT_BYTES-4;
    const uint32_t n=energy_history_get(&rows,4)-0x51010000u;
    if(n>EVENT_CAP||energy_history_get(&crc,4)!=energy_history_crc32(buf,EVENT_BYTES-4))return;
    /* Keep all current-boot rows. Fill the space before them backwards so
     * the newest valid checkpoint rows survive, in their original order. */
    const size_t free_rows=EVENT_CAP-e->count;
    const size_t reserved=n<free_rows?n:free_rows;
    if(!reserved)return;
    if(e->count)memmove(e->rows+reserved,e->rows,e->count*sizeof *e->rows);
    size_t first=reserved;
    for(size_t i=n;i && first;i--){
        const uint8_t *p=rows+(i-1)*EVENT_ROW_BYTES;
        energy_event_t r={0};
        r.start=energy_history_get(&p,4);
        r.end=energy_history_get(&p,4);
        r.source=*p++;
        r.status=*p&127;
        r.recovered=*p++>>7;
        if(!r.end||r.end>now||r.end<r.start||now-r.end>86400||r.source>=6||
           (r.status!=ENERGY_DISPLAY_STALE&&r.status!=ENERGY_DISPLAY_INVALID))continue;
        e->rows[--first]=r;
    }
    e->count+=reserved-first;
    if(first && e->count)memmove(e->rows,e->rows+first,e->count*sizeof *e->rows);
}

typedef struct {
    uint8_t mask[EVENT_WIDTH+1],shade[EVENT_WIDTH+1];
} energy_overlay_t;

static inline int energy_event_x(uint32_t time,uint32_t now,uint32_t span)
{
    if(time>=now)return EVENT_WIDTH;
    if(now-time>span)return -1;
    return EVENT_WIDTH-(int)(((now-time)*EVENT_WIDTH+span/2)/span);
}

/* Inclusive bounds. Only the fill gets a two-pixel minimum, extending
 * towards the past to leave the first recovered sample clear if possible. */
static inline void energy_widen_fill(int *left,int *right)
{
    if(*right<1)*right=1;
    if(*left>=*right)*left=*right-1;
}

/* Subpixel gaps can have an empty data mask. */
static inline bool energy_event_band(energy_event_t r,uint32_t now,uint32_t span,
                                     unsigned sources,int *left,int *right)
{
    if(!span||r.source>=6||!(sources&(1u<<r.source))||r.start>now)return false;
    int a=energy_event_x(r.start,now,span);
    int b=energy_event_x(r.end?r.end:now,now,span);
    if(b<0)return false;
    if(r.end && r.end<=now && r.recovered)b--;
    *left=a<0?0:a;
    *right=b;
    return true;
}

static inline void energy_overlay_build(energy_overlay_t *o,const energy_events_t *e,
                                        uint32_t now,uint32_t span,unsigned sources)
{
    memset(o,0,sizeof *o);
    if(!e)return;
    for(size_t i=0;i<e->count;i++){
        const energy_event_t r=e->rows[i];
        int left,right;
        if(!energy_event_band(r,now,span,sources,&left,&right))continue;
        /* Never widen the data mask. Other sources remain visible. */
        for(int x=left;x<=right;x++)o->mask[x]|=1u<<r.source;
        energy_widen_fill(&left,&right);
        for(int x=left;x<=right;x++)o->shade[x]=1;
    }
}

static inline int energy_band_nearest(const energy_overlay_t *o,int x)
{
    if(x<0||x>EVENT_WIDTH)return -1;
    for(int d=0;d<=EVENT_TAP_RADIUS;d++){
        if(x>=d && o->shade[x-d])return x-d;
        if(x+d<=EVENT_WIDTH && o->shade[x+d])return x+d;
    }
    return -1;
}
