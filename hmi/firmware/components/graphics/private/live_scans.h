#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { LIVE_SCAN_LIMIT=30000 };
typedef struct {
    uint64_t last_us;
    int last_count;
    bool valid;
    uint32_t n,edges,gaps,same,max_us,lost;
} live_scans_t;

/* A rising edge increments PCNT until the hardware limit resets it to zero.
 * Discard samples long enough to make wrap count ambiguous at 39.024 Hz. */
static inline void live_sample(live_scans_t *s,uint64_t us,int count)
{
    if(count<0){s->valid=false;s->lost++;return;}
    uint64_t dt=us-s->last_us;
    if(s->valid && dt<700000000u){
        int edges=count-s->last_count;
        if(edges<0)edges+=LIVE_SCAN_LIMIT;
        s->n++;
        s->edges+=(uint32_t)edges;
        if(edges==0)s->same++;
        else s->gaps+=(uint32_t)(edges-1);
        if(dt>s->max_us)s->max_us=(uint32_t)dt;
    }else if(s->valid)s->lost++;
    s->last_count=count;
    s->last_us=us;
    s->valid=true;
}
