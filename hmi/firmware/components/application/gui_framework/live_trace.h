#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>

/* LVGL is the sole producer. Diagnostics consumes copies on another core.
 * The timestamps use the same monotonic microsecond clock as HMI_SCAN.
 * mode: 0 outside Energy, 1 kW, 2 A. Markers describe work since the
 * preceding rendered completion, not necessarily work on the visible page. */
enum { TRACE_CAP=32 };
typedef struct {
    uint64_t end_us,gap_us,slot_us,view_us,chart_us,render_us;
    uint32_t reduce_us,chart_calls;
    unsigned buckets,mode;
    bool active;
} live_record_t;
typedef struct {
    live_record_t pending,items[TRACE_CAP];
    uint64_t previous_us;
    bool started;
    atomic_uint head,tail,dropped;
} live_trace_t;
extern live_trace_t energy_trace;

static inline void trace_frame(live_trace_t *q,uint64_t now,unsigned mode)
{
    live_record_t *r=&q->pending;
    r->gap_us=q->started && now>=q->previous_us ? now-q->previous_us : 0;
    q->previous_us=now;
    q->started=true;
    if(r->gap_us>50000 || r->slot_us || r->buckets>1){
        r->end_us=now;
        r->mode=mode;
        unsigned head=atomic_load_explicit(&q->head,memory_order_relaxed);
        if(head-atomic_load_explicit(&q->tail,memory_order_acquire)<TRACE_CAP){
            q->items[head%TRACE_CAP]=*r;
            atomic_store_explicit(&q->head,head+1,memory_order_release);
        }else atomic_fetch_add_explicit(&q->dropped,1,memory_order_relaxed);
    }
    *r=(live_record_t){0};
}

static inline bool trace_pop(live_trace_t *q,live_record_t *out)
{
    unsigned tail=atomic_load_explicit(&q->tail,memory_order_relaxed);
    if(tail==atomic_load_explicit(&q->head,memory_order_acquire))return false;
    *out=q->items[tail%TRACE_CAP];
    atomic_store_explicit(&q->tail,tail+1,memory_order_release);
    return true;
}
static inline unsigned trace_lost(const live_trace_t *q)
{
    return atomic_load_explicit(&q->dropped,memory_order_relaxed);
}
