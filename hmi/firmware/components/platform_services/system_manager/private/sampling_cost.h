#pragma once
#include <stdint.h>

/* Zero samples means unavailable. Durations use unsigned microsecond deltas.
 * The end timestamp is modulo 2^32, like the short sampling windows. */
typedef struct { uint32_t count,total,peak,at; } sampling_cost_t;

static inline void sampling_cost_add(sampling_cost_t *cost,uint32_t start,uint32_t end)
{
    const uint32_t dt=end-start;
    if(!cost->count||dt>cost->peak){
        cost->peak=dt;
        cost->at=end;
    }
    cost->count++;
    cost->total+=dt;
}
