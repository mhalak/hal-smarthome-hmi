#pragma once
/* On-device energy history for the live chart. Pure: no LVGL, transport or
 * clock; host-tested in hmi/tests/unit/test_energy_history.py.
 *
 * One rolling buffer per series at the finest chart resolution: a slot every
 * 1.25 min, 48 slots per hour, 1152 slots = 24 h. Every time base shows
 * ENERGY_CHART_POINTS points: 1 h shows the slots themselves, 6 h averages
 * groups of 6 slots and 24 h groups of 24, so zooming in keeps the detail.
 *
 * Slots are counted on the caller's clock (now_ms / slot): the monotonic
 * boot clock, or UTC once known. The chart is relative ("-60m" ... "Now"). The current
 * slot is the running average of the valid samples so far. Slots without a
 * valid sample stay gaps, never zero. Powers are kept as float W, phase
 * currents as 0.1 A steps in int16 (ENERGY_HISTORY_GAP marks a gap). The
 * history lives in PSRAM (about 21 KB); energy_history_record.h saves and
 * restores it across restarts once the clock is wall-clock UTC. */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "energy_view_model.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { ENERGY_HISTORY_SLOT_MS=75000, ENERGY_HISTORY_SLOTS=1152 };
#define ENERGY_HISTORY_GAP INT16_MIN

typedef struct { double sum; uint32_t count; } energy_history_sum_t;
typedef struct {
    bool started;
    uint64_t slot;                              /* current slot index on the clock */
    size_t head;                                /* ring position of the current slot */
    float pv[ENERGY_HISTORY_SLOTS],house[ENERGY_HISTORY_SLOTS],grid[ENERGY_HISTORY_SLOTS];
    int16_t phase[3][ENERGY_HISTORY_SLOTS];     /* deciamperes */
    energy_history_sum_t sum_pv,sum_house,sum_grid;   /* current slot */
    energy_history_sum_t sum_phase[3];
    /* Bumped by every change that is not a plain accumulation into the current slot (start, slot
     * advance, reset, rebase, restore); it survives reset. A cached view is valid only for the same
     * slot and revision: the head index alone repeats every 1152 slots. Not part of the saved record. */
    uint32_t revision;
} energy_history_t;

/* Slots covered by a time base; unknown values fall back to 24 h. */
static inline size_t energy_history_span_slots(energy_history_span_t span)
{
    switch(span){
    case ENERGY_SPAN_1H: return ENERGY_HISTORY_SLOTS/24;
    case ENERGY_SPAN_6H: return ENERGY_HISTORY_SLOTS/4;
    case ENERGY_SPAN_24H:
    default: return ENERGY_HISTORY_SLOTS;
    }
}

static inline float energy_history_average(energy_history_sum_t s)
{
    return s.count?(float)(s.sum/(double)s.count):NAN;
}

/* A slot average in A as deciamperes; a gap stays a gap. */
static inline int16_t energy_history_deciamps(float amps)
{
    if(isnan(amps))return ENERGY_HISTORY_GAP;
    const double d=round((double)amps*10.0);
    return d>INT16_MAX?INT16_MAX:d<=ENERGY_HISTORY_GAP?(int16_t)(ENERGY_HISTORY_GAP+1):(int16_t)d;
}

static inline double energy_history_amps(int16_t deciamps)
{
    return deciamps==ENERGY_HISTORY_GAP?NAN:deciamps/10.0;
}

static inline void energy_history_clear_slot(energy_history_t *h,size_t i)
{
    h->pv[i]=h->house[i]=h->grid[i]=NAN;
    for(size_t p=0;p<3;p++)h->phase[p][i]=ENERGY_HISTORY_GAP;
}

static inline void energy_history_clear(energy_history_t *h)
{
    for(size_t i=0;i<ENERGY_HISTORY_SLOTS;i++)energy_history_clear_slot(h,i);
}

static inline void energy_history_reset(energy_history_t *h)
{
    if(!h)return;
    const uint32_t revision=h->revision+1u;
    memset(h,0,sizeof *h);
    h->revision=revision;
    energy_history_clear(h);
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
    const uint64_t slot=now_ms/ENERGY_HISTORY_SLOT_MS;
    if(!h->started){
        energy_history_reset(h);
        h->started=true;
        h->slot=slot;
    }else if(slot<h->slot){
        return;                         /* a clock running backwards never rewrites history */
    }else if(slot>h->slot){
        h->revision++;
        const uint64_t steps=slot-h->slot;
        if(steps>=ENERGY_HISTORY_SLOTS){
            energy_history_clear(h);
            h->head=0;
        }else{
            h->pv[h->head]=energy_history_average(h->sum_pv);
            h->house[h->head]=energy_history_average(h->sum_house);
            h->grid[h->head]=energy_history_average(h->sum_grid);
            for(size_t p=0;p<3;p++)
                h->phase[p][h->head]=energy_history_deciamps(energy_history_average(h->sum_phase[p]));
            for(uint64_t i=0;i<steps;i++){
                h->head=(h->head+1)%ENERGY_HISTORY_SLOTS;
                energy_history_clear_slot(h,h->head);
            }
        }
        h->sum_pv=h->sum_house=h->sum_grid=(energy_history_sum_t){0.0,0};
        for(size_t p=0;p<3;p++)h->sum_phase[p]=(energy_history_sum_t){0.0,0};
        h->slot=slot;
    }
    energy_history_accumulate(&h->sum_pv,d->pv);
    energy_history_accumulate(&h->sum_house,d->house);
    energy_history_accumulate(&h->sum_grid,d->grid);
    /* Measured phase current only: a negative current is not a reading. */
    for(size_t p=0;p<3;p++)
        if(d->phase_current[p].watts>=0.0)energy_history_accumulate(&h->sum_phase[p],d->phase_current[p]);
}

static inline void energy_history_include(energy_history_sum_t *s,double watts)
{
    if(isnan(watts))return;
    s->sum+=watts;
    s->count++;
}

static inline energy_display_reading_t energy_history_reading(energy_history_sum_t s)
{
    if(!s.count)return (energy_display_reading_t){ENERGY_DISPLAY_MISSING,NAN};
    return (energy_display_reading_t){ENERGY_DISPLAY_VALID,s.sum/(double)s.count};
}

/* One chart point: the average of the valid slots of its group, point p of ENERGY_CHART_POINTS
 * (0 oldest, the last one ends with the current slot). The oracle for every cached view. */
static inline void energy_history_bucket(const energy_history_t *h,energy_history_span_t span,size_t p,
                                         energy_display_hour_t *out,energy_chart_weights_t *weights)
{
    const size_t per=energy_history_span_slots(span)/ENERGY_CHART_POINTS;
    energy_history_sum_t pv={0.0,0},house={0.0,0},grid={0.0,0};
    energy_history_sum_t phase[3]={{0.0,0},{0.0,0},{0.0,0}};
    const size_t first_age=(ENERGY_CHART_POINTS-1-p)*per;
    for(size_t age=first_age;age<first_age+per;age++){
        if(age==0){
            /* The current slot counts as its running average. */
            energy_history_include(&pv,energy_history_average(h->sum_pv));
            energy_history_include(&house,energy_history_average(h->sum_house));
            energy_history_include(&grid,energy_history_average(h->sum_grid));
            for(size_t k=0;k<3;k++)
                energy_history_include(&phase[k],energy_history_average(h->sum_phase[k]));
            continue;
        }
        const size_t i=(h->head+ENERGY_HISTORY_SLOTS-age)%ENERGY_HISTORY_SLOTS;
        energy_history_include(&pv,h->pv[i]);
        energy_history_include(&house,h->house[i]);
        energy_history_include(&grid,h->grid[i]);
        for(size_t k=0;k<3;k++)energy_history_include(&phase[k],energy_history_amps(h->phase[k][i]));
    }
    out->pv=energy_history_reading(pv);
    out->house=energy_history_reading(house);
    out->grid=energy_history_reading(grid);
    for(size_t k=0;k<3;k++)out->phase[k]=energy_history_reading(phase[k]);
    if(weights){
        weights->house=(uint8_t)house.count;
        for(size_t k=0;k<3;k++)weights->phase[k]=(uint8_t)phase[k].count;
    }
}

/* ENERGY_CHART_POINTS points oldest to newest over the given time base; the
 * last point ends with the current slot. Each point averages the valid slots
 * of its group. Returns the point count, 0 before any sample. */
static inline size_t energy_history_view(const energy_history_t *h,energy_history_span_t span,
                                         energy_display_hour_t out[ENERGY_CHART_POINTS])
{
    if(!h||!out||!h->started)return 0;
    for(size_t p=0;p<ENERGY_CHART_POINTS;p++)energy_history_bucket(h,span,p,&out[p],NULL);
    return ENERGY_CHART_POINTS;
}

/* Cached view (#121). The 48 points live in the caller's persistent buffer `out`, which the caller
 * must pass unchanged between calls and not modify. Keep sample weights alongside the cached view.
 * Within one slot only the newest point can change (it holds the running average), so one bucket is
 * recomputed; a new slot slides every age group and a span, buffer, revision or restart change
 * invalidates everything, so 48 are rebuilt. The result always equals energy_history_view. */
typedef struct {
    bool valid;
    energy_history_span_t span;
    uint64_t slot;
    uint32_t revision;
    const energy_display_hour_t *buffer;
    size_t rebuilt;                 /* buckets computed by the last call, for tests and diagnostics */
    energy_chart_weights_t weights[ENERGY_CHART_POINTS];
} energy_history_view_cache_t;

static inline void energy_history_view_cache_init(energy_history_view_cache_t *c)
{
    if(c)memset(c,0,sizeof *c);
}

static inline size_t energy_history_view_cached(const energy_history_t *h,energy_history_view_cache_t *c,
                                                energy_history_span_t span,
                                                energy_display_hour_t out[ENERGY_CHART_POINTS])
{
    if(!h||!c||!out)return 0;
    c->rebuilt=0;
    if(!h->started){c->valid=false;return 0;}
    const bool current=c->valid&&c->span==span&&c->slot==h->slot&&c->revision==h->revision&&c->buffer==out;
    if(current){
        const size_t last=ENERGY_CHART_POINTS-1;
        energy_history_bucket(h,span,last,&out[last],&c->weights[last]);
        c->rebuilt=1;
    }else{
        for(size_t p=0;p<ENERGY_CHART_POINTS;p++)energy_history_bucket(h,span,p,&out[p],&c->weights[p]);
        c->rebuilt=ENERGY_CHART_POINTS;
        c->valid=true;
        c->span=span;
        c->slot=h->slot;
        c->revision=h->revision;
        c->buffer=out;
    }
    return ENERGY_CHART_POINTS;
}

#ifdef __cplusplus
}
#endif
