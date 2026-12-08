#pragma once
/* On-device 24-hour energy history for the live chart. Pure: no LVGL,
 * transport or clock; host-tested in hmi/tests/unit/test_energy_history.py.
 *
 * Hours are counted on the caller's monotonic clock (now_ms / 1 h), so the
 * chart is relative ("-24h" ... "Now"), not wall-clock aligned. The current
 * hour is the running average of the valid samples so far; completed hours
 * keep their average. Hours without a valid sample stay gaps, never zero.
 * The history lives in RAM and starts empty after a restart. */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "energy_view_model.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { ENERGY_HISTORY_HOUR_MS=3600000 };

typedef struct { double sum; uint32_t count; } energy_history_sum_t;
typedef struct {
    bool started;
    uint64_t hour;                                       /* current hour index */
    energy_display_hour_t done[ENERGY_HISTORY_HOURS-1];  /* closed hours, oldest first */
    energy_history_sum_t pv,house,grid;                  /* current hour */
} energy_history_t;

static inline energy_display_reading_t energy_history_average(energy_history_sum_t s)
{
    if(!s.count)return (energy_display_reading_t){ENERGY_DISPLAY_MISSING,NAN};
    return (energy_display_reading_t){ENERGY_DISPLAY_VALID,s.sum/(double)s.count};
}

static inline energy_display_hour_t energy_history_gap(void)
{
    const energy_display_reading_t none={ENERGY_DISPLAY_MISSING,NAN};
    energy_display_hour_t h;
    h.pv=h.house=h.grid=none;
    return h;
}

static inline void energy_history_reset(energy_history_t *h)
{
    if(!h)return;
    memset(h,0,sizeof *h);
    for(size_t i=0;i<ENERGY_HISTORY_HOURS-1;i++)h->done[i]=energy_history_gap();
}

static inline void energy_history_push(energy_history_t *h,energy_display_hour_t closed)
{
    memmove(&h->done[0],&h->done[1],sizeof h->done-sizeof h->done[0]);
    h->done[ENERGY_HISTORY_HOURS-2]=closed;
}

static inline void energy_history_accumulate(energy_history_sum_t *s,energy_display_reading_t r)
{
    if(!energy_display_valid(r))return;
    s->sum+=r.watts;
    s->count++;
}

static inline void energy_history_add(energy_history_t *h,uint64_t now_ms,
                                      const energy_display_data_t *d)
{
    if(!h||!d)return;
    const uint64_t hour=now_ms/ENERGY_HISTORY_HOUR_MS;
    if(!h->started){
        energy_history_reset(h);
        h->started=true;
        h->hour=hour;
    }else if(hour<h->hour){
        return;                         /* a clock running backwards never rewrites history */
    }else if(hour>h->hour){
        const uint64_t steps=hour-h->hour;
        if(steps>=ENERGY_HISTORY_HOURS){
            for(size_t i=0;i<ENERGY_HISTORY_HOURS-1;i++)h->done[i]=energy_history_gap();
        }else{
            energy_display_hour_t closed;
            closed.pv=energy_history_average(h->pv);
            closed.house=energy_history_average(h->house);
            closed.grid=energy_history_average(h->grid);
            energy_history_push(h,closed);
            for(uint64_t i=1;i<steps;i++)energy_history_push(h,energy_history_gap());
        }
        h->pv=h->house=h->grid=(energy_history_sum_t){0.0,0};
        h->hour=hour;
    }
    energy_history_accumulate(&h->pv,d->pv);
    energy_history_accumulate(&h->house,d->house);
    energy_history_accumulate(&h->grid,d->grid);
}

/* Oldest to newest, the last slot being the current hour. 0 before any sample. */
static inline size_t energy_history_view(const energy_history_t *h,
                                         energy_display_hour_t out[ENERGY_HISTORY_HOURS])
{
    if(!h||!out||!h->started)return 0;
    for(size_t i=0;i<ENERGY_HISTORY_HOURS-1;i++)out[i]=h->done[i];
    out[ENERGY_HISTORY_HOURS-1].pv=energy_history_average(h->pv);
    out[ENERGY_HISTORY_HOURS-1].house=energy_history_average(h->house);
    out[ENERGY_HISTORY_HOURS-1].grid=energy_history_average(h->grid);
    return ENERGY_HISTORY_HOURS;
}

#ifdef __cplusplus
}
#endif
